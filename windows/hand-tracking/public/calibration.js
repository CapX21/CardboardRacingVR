// Calibración de los gestos: de unos segundos de cada gesto salen los límites para esa mano y esa cámara. Lógica pura
// (sin página), con pruebas en test/calibration.test.js.
import { GESTURE_DEFAULTS, HandMouse, shapeOf } from './hand-mouse.js';

const q = (a, p) => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.min(s.length - 1, Math.floor(p * s.length))] : NaN; };
const mid = (a) => q(a, 0.5);
const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
const round = (v) => +v.toFixed(3);
const handOf = (s) => s.hands.find((h) => h.handedness === 'Right') || s.hands[0] || null;

// samples: [{ t (ms), hands, aspect }] → medidas de cada fotograma con mano
const measure = (samples) => samples.filter(handOf).map((s) => { const h = handOf(s); return { pinch: h.pinchRatio, ...pick(shapeOf(h, s.aspect)) }; });
const pick = ({ gap, pinky, index, middle, ring }) => ({ gap, pinky, index, middle, ring });

// Veces que se juntan los dedos en una serie de distancias, y cuánto se cierran y se abren.
export function touches(series) {
  const lo = q(series, 0.03), hi = q(series, 0.9), range = hi - lo;
  if (!(range > 0.2)) return { count: 0 };
  const mins = [], maxs = [];
  let closed = false, min = Infinity, max = -Infinity;
  for (const v of series) {
    if (!closed && v < lo + 0.4 * range) { closed = true; if (max > -Infinity) maxs.push(max); max = -Infinity; }
    else if (closed && v > lo + 0.6 * range) { closed = false; mins.push(min); min = Infinity; }
    if (closed) min = Math.min(min, v); else max = Math.max(max, v);
  }
  if (closed) mins.push(min); else if (max > -Infinity) maxs.push(max);
  return { count: mins.length, closed: mid(mins), open: mid(maxs.length ? maxs : [hi]) };
}

// ¿Sirve lo grabado? Devuelve null si sí, o qué corregir.
export function checkStep(id, samples, rec = {}) {
  const m = measure(samples);
  if (m.length < 15) return 'Casi no vi tu mano. Acércala un poco y busca más luz.';
  const med = (k) => mid(m.map((f) => f[k]));
  switch (id) {
    case 'open': return med('ring') < 1.12 || med('pinch') < 0.5 ? 'Abre la mano con los dedos estirados, de frente a la cámara.' : null;
    case 'pinch': return touches(m.map((f) => f.pinch)).count < 3 ? 'Conté menos de 3 pinzas. Junta pulgar e índice y sepáralos bien cada vez.' : null;
    case 'fist': return med('middle') > 1.1 ? 'Cierra el puño del todo.' : null;
    case 'together':
      if (med('index') < 0.9 || med('middle') < 0.9) return 'Estira el índice y el medio.';
      return med('ring') > 1.28 ? 'Dobla el anular y el meñique.' : null;
    case 'apart':
      if (med('ring') > 1.28) return 'Dobla el anular y el meñique.';
      return rec.together && med('gap') - mid(measure(rec.together).map((f) => f.gap)) < 0.15 ? 'Separa más el índice del medio, como una V.' : null;
    case 'right': return touches(m.map((f) => f.pinky)).count < 3 ? 'Conté menos de 3 toques. Junta pulgar y meñique y sepáralos bien cada vez.' : null;
  }
  return null;
}

// rec: { open, pinch, fist, together, apart, right }; un paso que falte deja sus valores normales.
export function calibrate(rec) {
  const c = { ...GESTURE_DEFAULTS };
  const m = Object.fromEntries(Object.entries(rec).filter(([, s]) => s?.length).map(([k, s]) => [k, measure(s)]));
  const col = (id, k) => m[id].map((f) => f[k]);
  const limits = (t, on, off) => {
    const range = t.open - t.closed;
    c[on] = round(clamp(t.closed + 0.22 * range, 0.2, 0.5));
    c[off] = round(Math.max(c[on] + 0.05, Math.min(c[on] * 1.5, t.closed + 0.7 * range)));
  };
  if (m.pinch) {
    const t = touches(col('pinch', 'pinch'));
    if (t.count) {
      limits(t, 'pinchOn', 'pinchOff');
      // En la pinza el índice se separa del medio; en el puño no. El límite va entre los dos.
      const gap = q(m.pinch.filter((f) => f.pinch < c.pinchOn).map((f) => f.gap), 0.2), fist = m.fist ? q(col('fist', 'gap'), 0.8) : 0.5;
      c.pinchGap = round(gap > fist ? clamp((gap + fist) / 2, 0.3, 0.8) : clamp(gap * 0.95, 0.3, 0.65));
    }
  }
  if (m.right) {
    const t = touches(col('right', 'pinky'));
    if (t.count) {
      limits(t, 'rightOn', 'rightOff');
      const at = m.right.filter((f) => f.pinky < c.rightOn);
      if (at.length) c.rightRing = round(clamp(q(at.map((f) => f.ring), 0.2) * 0.97, 1, GESTURE_DEFAULTS.rightRing));
    }
  }
  if (m.together && m.apart) {
    const a = mid(col('together', 'gap')), b = mid(col('apart', 'gap'));
    if (b > a) { c.gapOn = round(clamp(a + 0.4 * (b - a), 0.2, 0.8)); c.gapOff = round(clamp(a + 0.65 * (b - a), c.gapOn + 0.05, 1)); }
    const two = [...m.together, ...m.apart];
    c.twoOpen = round(clamp(q(two.map((f) => Math.min(f.index, f.middle)), 0.15) * 0.97, 0.9, GESTURE_DEFAULTS.twoOpen));
    // Anular doblado: tan holgado como haga falta, sin llegar a la mano abierta
    const need = q(two.map((f) => f.ring), 0.85) + 0.04, open = m.open ? q(col('open', 'ring'), 0.2) - 0.08 : 1.28;
    c.twoShut = round(clamp(need, GESTURE_DEFAULTS.twoShut, Math.max(GESTURE_DEFAULTS.twoShut, open)));
  }
  return c;
}

// Pasa lo grabado por el mismo código que mueve el mouse y cuenta lo que reconoce.
export function verify(rec, limits, base = { zoneSize: 0.4 }) {
  const run = (samples) => {
    const hm = new HandMouse(), r = { left: 0, right: 0, scroll: 0, frames: 0 };
    let down = false;
    for (const s of samples) {
      const o = hm.update(s.hands, { ...base, ...limits, aspect: s.aspect }, s.t);
      if (!o) { down = false; continue; }
      if (o.down && !down) r.left++;
      down = o.down; if (o.right) r.right++;
      if (s.t - samples[0].t > 500) { r.frames++; if (hm.touching) r.scroll++; }
    }
    return r;
  };
  const R = Object.fromEntries(Object.entries(rec).filter(([, s]) => s?.length).map(([k, s]) => [k, run(s)]));
  const count = (id, key, done) => {
    if (!R[id]) return { state: 'skipped' };
    const total = touches(measure(rec[id]).map((f) => f[key])).count;
    return { state: done >= total * 0.8 ? 'good' : done >= total * 0.5 ? 'fair' : 'bad', done: Math.min(done, total), total };
  };
  const share = (r) => (r?.frames ? r.scroll / r.frames : 0);
  const scroll = R.together && R.apart ? { on: share(R.together), off: share(R.apart) } : null;
  const loose = ['open', 'fist', 'together', 'apart'].reduce((n, id) => n + (R[id] ? R[id].left + R[id].right : 0), 0) + (R.pinch?.right || 0) + (R.right?.left || 0);
  return {
    left: count('pinch', 'pinch', R.pinch?.left ?? 0),
    right: count('right', 'pinky', R.right?.right ?? 0),
    scroll: !scroll ? { state: 'skipped' } : { state: scroll.on > 0.8 && scroll.off < 0.15 ? 'good' : scroll.on > 0.5 && scroll.off < 0.4 ? 'fair' : 'bad', ...scroll },
    loose,   // clics que nadie pidió
  };
}
