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
const SCROLL_END_MS = 120;  // …y dejar de verse esto para terminar el scroll
const ENTRY_MS = 200;       // al aparecer, la mano aún se está colocando: ni mueve el cursor ni decide la dirección del scroll
const SCROLL_RESUME_MS = 1000; // la dirección se conserva entre pasadas aunque la mano salga de cámara (medido: 0,5–0,7 s)
const SCROLL_START = 0.02;  // recorrido que fija la dirección (parte del alto de la imagen)
const SCROLL_BACK = 0.02;   // retroceso que cuenta como "está volviendo" (menos es temblor)
const SCROLL_AGAIN = 0.015; // avance que empieza la pasada siguiente
const COAST_MS = 250;       // inercia durante la vuelta
const SCROLL_UNITS = 2250;  // rueda al recorrer el alto de la imagen con velocidad ×1: casi 19 muescas de 120
const WHEEL_STEP = 40;      // un tercio de muesca: una línea en la mayoría de programas

const clamp01 = (v) => Math.min(1, Math.max(0, v));

// Se sigue la base de los dedos índice y medio, no la punta: casi no se mueve al hacer la pinza.
export const anchorOf = (hand) => [0, 1].map((k) => (hand.landmarks[5][k] + hand.landmarks[9][k]) / 2);

// Forma de la mano. aspect = alto / ancho de la imagen (las coordenadas van de 0 a 1 en cada eje).
//   pinky: distancia pulgar–meñique / palma; ext: cuánto se estira cada dedo (punta frente a nudillo medio, desde la
//   muñeca): > 1,15 estirado, < 1 doblado.
export function shapeOf(hand, aspect = 0.5625) {
  const p = hand.landmarks;
  const d = (a, b) => Math.hypot(p[a][0] - p[b][0], (p[a][1] - p[b][1]) * aspect, (p[a][2] || 0) - (p[b][2] || 0));
  const palm = Math.max(1e-6, d(0, 9));
  const ext = (tip, pip) => d(tip, 0) / Math.max(1e-6, d(pip, 0));
  return { pinky: d(4, 20) / palm, index: ext(8, 6), middle: ext(12, 10), ring: ext(16, 14), little: ext(20, 18) };
}
// Dos dedos: índice y medio estirados, anular y meñique doblados. Más tolerante una vez empezado (keep).
export const isTwoFingers = (s, keep = false) => {
  const open = keep ? 1.03 : 1.12, shut = keep ? 1.2 : 1.05;
  return s.index > open && s.middle > open && s.ring < shut && s.little < shut;
};

export class HandMouse {
  constructor() { this.dir = 0; this.scrollEnd = -1e9; this.last = null; this.reset(); }

  reset() {
    this.anchor = null; this.seen = 0; this.down = false; this.armed = false; this.dragging = false;
    this.fx = new OneEuro(1.2, 12); this.fy = new OneEuro(1.2, 12);
    this.history = []; this.out = null; this.off = [0, 0]; this.held = null; this.downFrom = null;
    this.lastDown = null; this.t = 0; this.zone = null;
    this.scrolling = false; this.twoSince = null; this.twoLast = -1e9; this.fs = new OneEuro(1.5, 12); this.turn = null; this.entered = null; this.forward = false; this.speed = 0;
    this.scrollT = 0;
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
        if (this.scrolling) this.scrollEnd = this.seen;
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
    if (!this.down && this.rightSince === null && this.armed && hand.pinchRatio < cfg.pinchOn && shape.middle > 1.15 && shape.ring > 1.15) {
      // Medio y anular estirados distinguen la pinza de cerrar el puño o de cambiar al gesto de scroll (anular medido:
      // ≥ 1,33 en pinzas, ≤ 1,12 en los demás)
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

  // Scroll como un touchpad con trinquete: la primera pasada fija la dirección; la vuelta para dar otra pasada no cuenta
  // (si no, la página retrocede) y la siguiente continúa. Al deshacer el gesto se puede empezar hacia el otro lado.
  scroll(hand, shape, cfg, t) {
    const two = !this.down && isTwoFingers(shape, this.scrolling);
    const dt = Math.min(100, Math.max(1, t - this.scrollT)); this.scrollT = t;
    if (two) { this.twoSince ??= t; this.twoLast = t; } else this.twoSince = null;
    if (!this.scrolling) {
      if (!two || t - this.twoSince < POSE_MS || !this.out) return 0;
      this.scrolling = true; this.wheelAcc = 0; this.fs.reset(); this.turn = null; this.speed = 0;
      if (t - this.scrollEnd > SCROLL_RESUME_MS) this.dir = 0;   // un corte breve conserva la dirección
      this.forward = false;
      this.rightSince = null;
    } else if (!two && t - this.twoLast > SCROLL_END_MS) {
      this.scrolling = false; this.scrollEnded = true; this.scrollEnd = this.twoLast;
      return 0;
    }
    if (!two) return 0;   // al deshacer el gesto las puntas se mueven solas: no cuenta
    const y = this.fs.filter((hand.landmarks[8][1] + hand.landmarks[12][1]) / 2, t);
    this.turn ??= y;
    if (t - this.entered < ENTRY_MS) { this.turn = y; return 0; }
    let moved = 0;   // avance de este fotograma (parte del alto de la imagen, siempre >= 0)
    if (!this.dir) {
      if (Math.abs(y - this.turn) > SCROLL_START) { this.dir = Math.sign(y - this.turn); this.forward = true; }
      else return 0;
    }
    const ahead = (y - this.turn) * this.dir;   // respecto al punto más avanzado (yendo) o más atrasado (volviendo)
    if (this.forward) {
      if (ahead > 0) { moved = ahead; this.turn = y; }
      else if (ahead < -SCROLL_BACK) { this.forward = false; this.turn = y; }
    } else if (ahead < 0) this.turn = y;
    else if (ahead > SCROLL_AGAIN) { this.forward = true; moved = ahead; this.turn = y; }
    // Al volver, la página sigue un poco por inercia para que las pasadas no vayan a tirones
    if (this.forward) this.speed += (1 - Math.exp(-dt / 80)) * (moved / dt - this.speed);
    else { this.speed *= Math.exp(-dt / COAST_MS); moved = this.speed * dt; }
    this.wheelAcc -= this.dir * moved * SCROLL_UNITS * (cfg.scrollSpeed ?? 1) * (cfg.scrollInvert ? -1 : 1);
    const n = Math.trunc(this.wheelAcc / WHEEL_STEP) * WHEEL_STEP;
    this.wheelAcc -= n;
    return n || 0;
  }

  // Clic derecho: pulgar con meñique, con índice y anular estirados (en el puño y en los dos dedos también se tocan). Uno por gesto.
  rightPinch(hand, shape, cfg, t) {
    const closed = shape.pinky < (this.rightSince === null ? cfg.pinchOn : cfg.pinchOff);
    const ok = closed && !this.down && hand.pinchRatio >= cfg.pinchOff && shape.index > 1.05 && shape.ring > 1.12;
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
