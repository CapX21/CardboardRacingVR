// Mouse con la mano: convierte los puntos de MediaPipe en posición del cursor (0..1 de la pantalla) y botón izquierdo.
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

const clamp01 = (v) => Math.min(1, Math.max(0, v));

// Se sigue la base de los dedos índice y medio, no la punta: casi no se mueve al hacer la pinza.
export const anchorOf = (hand) => [0, 1].map((k) => (hand.landmarks[5][k] + hand.landmarks[9][k]) / 2);

export class HandMouse {
  constructor() { this.reset(); }

  reset() {
    this.anchor = null; this.seen = 0; this.down = false; this.armed = false; this.dragging = false;
    this.fx = new OneEuro(1.2, 12); this.fy = new OneEuro(1.2, 12);
    this.history = []; this.out = null; this.off = [0, 0]; this.held = null; this.downFrom = null;
    this.lastDown = null; this.t = 0; this.zone = null;
  }

  // hands: [{ handedness, pinchRatio, landmarks }]; cfg: { pinchOn, pinchOff, zoneSize }; t en ms.
  // La zona (parte de la imagen que equivale a la pantalla) se coloca sola: empieza centrada en la mano y, si la mano
  // se sale, la acompaña. Así da igual hacia qué lado de la cámara tengas el brazo.
  // Devuelve { x, y, down } o null si no hay mano.
  update(hands, cfg, t) {
    const hand = this.pick(hands);
    if (!hand) {
      if (this.anchor && t - this.seen <= LOST_MS && this.out) return { ...this.out, down: this.down };
      if (this.anchor) this.reset();
      return null;
    }
    const dt = Math.max(0, t - this.t); this.t = t;
    this.anchor = anchorOf(hand); this.seen = t;

    // El filtro va sobre la posición en la imagen, para que mover la zona no lo altere
    const size = cfg.zoneSize;
    const f = [this.fx.filter(this.anchor[0] / size, t) * size, this.fy.filter(this.anchor[1] / size, t) * size];
    if (!this.zone) this.zone = [f[0] - size / 2, f[1] - size / 2];
    this.zone = this.zone.map((z, k) => {
      const follow = Math.min(f[k], Math.max(f[k] - size, z));
      return Math.min(1 - MARGIN - size, Math.max(MARGIN, follow));
    });
    const u = (f[0] - this.zone[0]) / size, v = (f[1] - this.zone[1]) / size;

    const open = hand.pinchRatio >= cfg.pinchOff;
    if (open) this.armed = true;   // una mano que aparece ya cerrada no hace clic
    const k = Math.max(0, 1 - dt / RETURN_MS);
    if (!this.down) this.off = this.off.map((o) => o * k);

    if (!this.down && this.armed && hand.pinchRatio < cfg.pinchOn) {
      this.down = true; this.dragging = false;
      const now = [clamp01(u + this.off[0]), clamp01(v + this.off[1])];
      const before = this.history.find((h) => t - h.t <= REWIND_MS);
      let at = before && Math.hypot(before.x - now[0], before.y - now[1]) < REWIND_MAX ? [before.x, before.y] : now;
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
    if (this.down && !this.dragging) {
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
    return { x, y, down: this.down };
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
