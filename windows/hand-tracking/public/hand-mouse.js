// Mouse con la mano: convierte los puntos de MediaPipe en posición del cursor (0..1 de la pantalla), clics y rueda.
// Sin DOM ni red, para poder probarlo con Node (test/hand-mouse.test.js).

// Filtro One Euro (Casiez et al. 2012): suaviza el temblor en reposo sin añadir retraso al mover rápido.
export class OneEuro {
  constructor(minCutoff = 1.2, beta = 0.03, dCutoff = 1.0) { Object.assign(this, { minCutoff, beta, dCutoff }); this.x = null; }
  static alpha(cutoff, dt) { const tau = 1 / (2 * Math.PI * cutoff); return 1 / (1 + tau / dt); }
  reset() { this.x = null; }
  filter(v, t) {
    if (this.x === null) { this.x = v; this.dx = 0; this.t = t; return v; }
    const dt = Math.max(1e-3, (t - this.t) / 1000); this.t = t;
    const dx = (v - this.x) / dt;
    this.dx += OneEuro.alpha(this.dCutoff, dt) * (dx - this.dx);
    const cutoff = this.minCutoff + this.beta * Math.abs(this.dx);
    this.x += OneEuro.alpha(cutoff, dt) * (v - this.x);
    return this.x;
  }
}

const LOST_MS = 200;        // fotogramas perdidos que se perdonan sin soltar el botón
const REWIND_MS = 120;      // al cerrar los dedos la mano se mueve: el clic va donde estaba el cursor antes
const REWIND_MAX = 0.05;    // …salvo que ibas moviéndote rápido
const DRAG_DEAD = 0.015;    // con la pinza cerrada el cursor queda quieto hasta moverte esto (1,5 % de la pantalla)
const DOUBLE_MS = 600;      // dos pinzas seguidas y cercanas caen en el mismo píxel: doble clic de Windows
const DOUBLE_DIST = 0.04;
const RETURN_MS = 150;      // tras el clic, lo que tarda el cursor en volver a coincidir con la mano
const SAME_HAND = 0.2;      // distancia máxima entre fotogramas para considerar que es la misma mano

const MARGIN = 0.08;        // la zona no se acerca más que esto al borde de la imagen (ahí la mano se pierde)

const POSE_MS = 80;         // un gesto tiene que durar esto para contar (al cambiar de gesto se pasa por formas intermedias)
const SCROLL_END_MS = 160;  // …y dejar de verse esto para terminar el scroll
const ENTRY_MS = 200;       // al aparecer, la mano aún se está colocando: ni mueve el cursor ni decide la dirección del scroll
// Separación entre las puntas de índice y medio / ancho de la palma. Medido: juntos 0,1–0,45; separados 0,7–1,4.
// Son los valores normales: el asistente de calibración (calibration.js) los ajusta a cada mano.
export const GESTURE_DEFAULTS = {
  pinchOn: 0.32, pinchOff: 0.48,   // pulgar–índice / palma: cerrar y soltar la pinza
  rightOn: 0.32, rightOff: 0.48,   // lo mismo con pulgar–meñique
  rightRing: 1.12,                 // anular estirado en el clic derecho
  gapOn: 0.45, gapOff: 0.6,        // índice y medio juntos: por debajo empieza el scroll y por encima se suelta
  pinchGap: 0.65,                  // en una pinza el índice se separa del medio (≥ 0,7); en un puño quedan pegados (≤ 0,6)
  twoOpen: 1.05, twoShut: 1.2,     // índice y medio estirados; anular doblado
};
const lim = (cfg, k) => cfg[k] ?? GESTURE_DEFAULTS[k];
const SCROLL_START = 0.012; // recorrido que empieza a contar (parte del alto de la imagen)
const SCROLL_REVERSE = 0.12; // …y el que hace falta para cambiar de sentido sin separar los dedos
const SCROLL_UNITS = 2250;  // rueda al recorrer el alto de la imagen con velocidad ×1: casi 19 muescas de 120
const WHEEL_STEP = 40;      // un tercio de muesca: una línea en la mayoría de programas

const clamp01 = (v) => Math.min(1, Math.max(0, v));

// Se sigue la base de los dedos índice y medio, no la punta: casi no se mueve al hacer la pinza.
export const anchorOf = (hand) => [0, 1].map((k) => (hand.landmarks[5][k] + hand.landmarks[9][k]) / 2);

// Forma de la mano. aspect = alto / ancho de la imagen (las coordenadas van de 0 a 1 en cada eje).
//   gap: separación entre las puntas de índice y medio / ancho de la palma; pinky: distancia pulgar–meñique / palma; ext: cuánto se estira cada dedo (punta frente a nudillo medio, desde la
//   muñeca): > 1,15 estirado, < 1 doblado.
export function shapeOf(hand, aspect = 0.5625) {
  const p = hand.landmarks;
  const d = (a, b) => Math.hypot(p[a][0] - p[b][0], (p[a][1] - p[b][1]) * aspect, (p[a][2] || 0) - (p[b][2] || 0));
  const palm = Math.max(1e-6, d(0, 9));
  const ext = (tip, pip) => d(tip, 0) / Math.max(1e-6, d(pip, 0));
  const gap = Math.hypot(p[8][0] - p[12][0], (p[8][1] - p[12][1]) * aspect) / Math.max(1e-6, Math.hypot(p[5][0] - p[17][0], (p[5][1] - p[17][1]) * aspect));
  return { gap, pinky: d(4, 20) / palm, index: ext(8, 6), middle: ext(12, 10), ring: ext(16, 14), little: ext(20, 18) };
}
// Dos dedos: índice y medio estirados, anular doblado. De frente a la cámara los dedos se ven cortos, así que los límites
// son holgados, y más una vez empezado (keep).
export const isTwoFingers = (s, keep = false, cfg = {}) => {
  const open = lim(cfg, 'twoOpen') - (keep ? 0.1 : 0), shut = lim(cfg, 'twoShut') + (keep ? 0.08 : 0);
  return s.index > open && s.middle > open && s.ring < shut;
};

export class HandMouse {
  constructor() { this.last = null; this.reset(); }

  reset() {
    this.anchor = null; this.seen = 0; this.down = false; this.armed = false; this.dragging = false;
    this.fx = new OneEuro(1.2, 12); this.fy = new OneEuro(1.2, 12);
    this.history = []; this.out = null; this.off = [0, 0]; this.held = null; this.downFrom = null;
    this.lastDown = null; this.t = 0; this.zone = null;
    this.scrolling = false; this.twoSince = null; this.twoLast = -1e9; this.fs = new OneEuro(1.5, 12); this.entered = null; this.touching = false; this.contact = 0; this.dir = 0;
    this.wheelAcc = 0; this.rightSince = null; this.rightDone = false; this.shape = null;
  }

  // hands: [{ handedness, pinchRatio, landmarks }]; cfg: { pinchOn, pinchOff, zoneSize, aspect, scrollSpeed, scrollInvert }; t en ms.
  // La zona (parte de la imagen que equivale a la pantalla) se coloca sola: empieza centrada en la mano y, si la mano
  // se sale, la acompaña. Así da igual hacia qué lado de la cámara tengas el brazo.
  // Devuelve { x, y, down, right, wheel } o null si no hay mano. right: clic derecho en este fotograma; wheel: unidades
  // de rueda (120 = una muesca, positivo = hacia arriba).
  update(hands, cfg, t) {
    const hand = this.pick(hands);
    if (!hand) {
      if (this.anchor && t - this.seen <= LOST_MS && this.out) return { ...this.out, down: this.down, right: false, wheel: 0 };
      if (this.anchor) {
        this.last = this.out;   // al volver, el cursor sigue donde estaba
        this.reset();
      }
      return null;
    }
    const dt = Math.max(0, t - this.t); this.t = t;
    this.anchor = anchorOf(hand); this.seen = t; this.entered ??= t;
    const entering = t - this.entered < ENTRY_MS;

    // El filtro va sobre la posición en la imagen, para que mover la zona no lo altere
    const size = cfg.zoneSize;
    const f = [this.fx.filter(this.anchor[0] / size, t) * size, this.fy.filter(this.anchor[1] / size, t) * size];
    if (!this.zone || (entering && this.last && !this.scrolling && !this.down)) {
      const at = this.last || { x: 0.5, y: 0.5 };
      this.zone = [f[0] - at.x * size, f[1] - at.y * size];
      if (this.last) this.settle = true;
    }
    this.zone = this.zone.map((z, k) => {
      const follow = Math.min(f[k], Math.max(f[k] - size, z));
      return Math.min(1 - MARGIN - size, Math.max(MARGIN, follow));
    });
    let u = (f[0] - this.zone[0]) / size, v = (f[1] - this.zone[1]) / size;

    if (this.settle) {   // cerca del borde de la imagen la zona no puede cuadrar del todo: el resto se recupera poco a poco
      this.settle = entering && !this.scrolling;
      this.off = [this.last.x - u, this.last.y - v];
    }

    const shape = this.shape = shapeOf(hand, cfg.aspect);
    const wheel = this.scroll(hand, shape, cfg, t);
    if (this.scrolling) {   // el cursor se queda quieto mientras tanto
      this.history = [];
      return { ...this.out, down: false, right: false, wheel };
    }
    if (this.scrollEnded) {
      // La mano ya no está donde empezó: se mueve la zona para seguir desde el cursor, sin salto
      this.scrollEnded = false;
      this.zone = f.map((p, k) => Math.min(1 - MARGIN - size, Math.max(MARGIN, p - [this.out.x, this.out.y][k] * size)));
      u = (f[0] - this.zone[0]) / size; v = (f[1] - this.zone[1]) / size;
      this.off = [this.out.x - u, this.out.y - v];
      this.armed = false;
    }

    const open = hand.pinchRatio >= cfg.pinchOff;
    if (open) this.armed = true;   // una mano que aparece ya cerrada no hace clic
    const k = Math.max(0, 1 - dt / RETURN_MS);
    if (!this.down && !entering) this.off = this.off.map((o) => o * k);

    const right = this.rightPinch(hand, shape, cfg, t);
    if (!this.down && this.rightSince === null && this.armed && hand.pinchRatio < cfg.pinchOn && shape.gap > lim(cfg, 'pinchGap') && (shape.index > 1.04 || shape.middle > 1.15)) {
      // Con los demás dedos estirados o doblados, el índice se separa del medio; al cerrar el puño, no
      this.down = true; this.dragging = false;
      const now = [clamp01(u + this.off[0]), clamp01(v + this.off[1])];
      let at = this.beforePinch(t, now);
      const l = this.lastDown;
      if (l && t - l.t < DOUBLE_MS && Math.hypot(l.x - at[0], l.y - at[1]) < DOUBLE_DIST) at = [l.x, l.y];
      this.lastDown = { t, x: at[0], y: at[1] };
      this.held = at; this.downFrom = [u, v];
    } else if (this.down && open) {
      this.down = false;
      const p = this.dragging ? this.off : [this.held[0] - u, this.held[1] - v];
      this.off = p;
      this.history = [];
    }

    let x, y;
    if (right) {
      const b = this.beforePinch(t, [clamp01(u + this.off[0]), clamp01(v + this.off[1])], POSE_MS);
      [x, y] = b;
      this.off = [x - u, y - v];
    } else if (this.down && !this.dragging) {
      [x, y] = this.held;
      if (Math.hypot(u - this.downFrom[0], v - this.downFrom[1]) > DRAG_DEAD) {
        // Empieza el arrastre desde donde está el cursor, sin salto
        this.dragging = true;
        this.off = [x - u, y - v];
        this.lastDown = null;
      }
    } else { x = clamp01(u + this.off[0]); y = clamp01(v + this.off[1]); }
    this.history.push({ t, x, y });
    while (this.history.length && t - this.history[0].t > 500) this.history.shift();
    this.out = { x, y };
    return { x, y, down: this.down, right, wheel: 0 };
  }

  // Dónde estaba el cursor antes de empezar a juntar los dedos.
  beforePinch(t, now, extra = 0) {
    const b = this.history.find((h) => t - h.t <= REWIND_MS + extra);
    return b && Math.hypot(b.x - now[0], b.y - now[1]) < REWIND_MAX ? [b.x, b.y] : now;
  }

  // Scroll como un touchpad: con índice y medio juntos los dedos "tocan" y la página los sigue; separados se vuelve sin
  // mover nada. El cursor queda quieto en los dos casos.
  scroll(hand, shape, cfg, t) {
    const two = !this.down && isTwoFingers(shape, this.scrolling, cfg);
    if (two) { this.twoSince ??= t; this.twoLast = t; } else this.twoSince = null;
    if (!this.scrolling) {
      if (!two || t - this.twoSince < POSE_MS || !this.out) return 0;
      this.scrolling = true; this.touching = false; this.fs.reset();
      this.rightSince = null;
    } else if (!two && t - this.twoLast > SCROLL_END_MS) {
      this.scrolling = this.touching = false; this.scrollEnded = true;
      return 0;
    }
    if (!two) return 0;   // al deshacer el gesto las puntas se mueven solas: no cuenta
    const y = this.fs.filter((hand.landmarks[8][1] + hand.landmarks[12][1]) / 2, t);
    const touch = shape.gap < lim(cfg, this.touching ? 'gapOff' : 'gapOn') && t - this.entered >= ENTRY_MS;
    if (!touch) { this.touching = false; return 0; }
    if (!this.touching) { this.touching = true; this.contact = y; this.dir = 0; this.wheelAcc = 0; return 0; }
    // Juego como el de un engranaje: poco para empezar (temblor) y más para invertir la marcha sin separar los dedos,
    // porque al final de cada pasada la mano rebota un poco.
    const d = y - this.contact;
    if (this.dir && d * this.dir > 0) this.contact = y;
    else if (Math.abs(d) > (this.dir ? SCROLL_REVERSE : SCROLL_START)) { this.dir = Math.sign(d); this.contact = y; }
    else return 0;
    this.wheelAcc -= d * SCROLL_UNITS * (cfg.scrollSpeed ?? 1) * (cfg.scrollInvert ? -1 : 1);
    const n = Math.trunc(this.wheelAcc / WHEEL_STEP) * WHEEL_STEP;
    this.wheelAcc -= n;
    return n || 0;
  }

  // Clic derecho: pulgar con meñique, con índice y anular estirados (en el puño y en los dos dedos también se tocan). Uno por gesto.
  rightPinch(hand, shape, cfg, t) {
    const closed = shape.pinky < (this.rightSince === null ? cfg.rightOn ?? cfg.pinchOn : cfg.rightOff ?? cfg.pinchOff);
    const ok = closed && !this.down && hand.pinchRatio >= cfg.pinchOff && shape.index > 1.05 && shape.ring > lim(cfg, 'rightRing');
    if (!ok) {
      if (!closed) { this.rightSince = null; this.rightDone = false; }
      else if (!this.rightDone) this.rightSince = null;
      return false;
    }
    this.rightSince ??= t;
    if (this.rightDone || t - this.rightSince < POSE_MS) return false;
    this.rightDone = true;
    return true;
  }

  // La misma mano mientras siga a la vista (la etiqueta derecha/izquierda a veces se confunde); si no, la derecha.
  pick(hands) {
    if (this.anchor) {
      let best = null, bestD = SAME_HAND;
      for (const h of hands) {
        const a = anchorOf(h), d = Math.hypot(a[0] - this.anchor[0], a[1] - this.anchor[1]);
        if (d < bestD) { best = h; bestD = d; }
      }
      return best;
    }
    return hands.find((h) => h.handedness === 'Right') || hands[0] || null;
  }
}
