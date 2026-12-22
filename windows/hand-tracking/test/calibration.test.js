import test from 'node:test';
import assert from 'node:assert/strict';
import { calibrate, checkStep, touches, verify } from '../public/calibration.js';
import { GESTURE_DEFAULTS } from '../public/hand-mouse.js';

// Mano esquemática (aspecto 1) con la forma que se pida: ext = [índice, medio, anular, meñique] (> 1,15 estirado)
const noise = (() => { let s = 7; return (a) => { s = (s * 16807) % 2147483647; return (s / 2147483647 - 0.5) * 2 * a; }; })();
function hand({ pinch = 0.9, gap = 0.7, ext = [1.35, 1.35, 1.35, 1.35], pinky = 1.8 }) {
  const lm = Array.from({ length: 21 }, () => [0.5, 0.5, 0]);
  lm[0] = [0.5, 0.7, 0]; lm[5] = [0.5, 0.5, 0]; lm[9] = [0.5, 0.5, 0]; lm[17] = [0.6, 0.5, 0];
  [[6, 8], [10, 12], [14, 16], [18, 20]].forEach(([pip, tip], i) => { lm[pip] = [0.5, 0.45, 0]; lm[tip] = [0.5, 0.7 - 0.25 * (ext[i] + noise(0.01)), 0]; });
  // Las puntas de índice y medio se separan hacia los lados lo que falte para la separación pedida
  const g = (gap + noise(0.02)) * 0.1, gx = Math.sqrt(Math.max(0, g * g - (lm[8][1] - lm[12][1]) ** 2)); lm[8][0] = 0.5 - gx / 2; lm[12][0] = 0.5 + gx / 2;
  lm[4] = [lm[20][0] - (pinky + noise(0.01)) * 0.2, lm[20][1], 0];
  return { handedness: 'Right', pinchRatio: pinch + noise(0.01), landmarks: lm };
}
let T = 0;
const rec = (ms, f) => { const a = []; T += 5000; for (let t = 0; t < ms; t += 40) a.push({ t: T + t, aspect: 1, hands: [hand(f(t))] }); return a; };
const pulse = (t, open, closed) => (t % 1400 > 900 ? closed : open);
const person = ({ closed = 0.16, wide = 0.9, pinchGap = 1.2, fistGap = 0.4, joined = 0.25, split = 1, ring = 0.9, two = 1.3, little = 0.2 } = {}) => ({
  open: rec(2500, () => ({})),
  pinch: rec(7000, (t) => ({ pinch: pulse(t, wide, closed), gap: pinchGap, ext: [1.12, 0.92, 0.6, 0.6], pinky: 1.2 })),
  fist: rec(2500, () => ({ pinch: closed + 0.05, gap: fistGap, ext: [0.95, 0.9, 0.8, 0.8], pinky: 0.6 })),
  together: rec(3000, () => ({ gap: joined, ext: [two, two, ring, 0.8], pinky: 1 })),
  apart: rec(3000, () => ({ gap: split, ext: [two, two, ring, 0.8], pinky: 1 })),
  right: rec(7000, (t) => ({ pinky: pulse(t, 1.6, little) })),
});
const allGood = (r) => { assert.equal(r.left.state, 'good', JSON.stringify(r)); assert.equal(r.right.state, 'good', JSON.stringify(r)); assert.equal(r.scroll.state, 'good', JSON.stringify(r)); assert.equal(r.loose, 0, JSON.stringify(r)); };

test('cuenta las veces que se juntan los dedos', () => {
  assert.equal(touches([1, 1, 0.2, 0.2, 1, 1, 0.3, 1, 1, 0.2, 1]).count, 3);
  assert.equal(touches([0.9, 0.92, 0.88, 0.9]).count, 0);
});

test('una mano normal pasa los pasos y queda cerca de los valores normales', () => {
  const p = person();
  for (const [id, s] of Object.entries(p)) assert.equal(checkStep(id, s, p), null, id);
  const c = calibrate(p); allGood(verify(p, c));
  assert.ok(Math.abs(c.pinchOn - GESTURE_DEFAULTS.pinchOn) < 0.06, String(c.pinchOn));
});

test('manos con las que fallan los valores normales funcionan tras calibrar', () => {
  // Dedos que no llegan a juntarse del todo en la imagen
  let p = person({ closed: 0.38, wide: 1.1, little: 0.36 });
  assert.equal(verify(p, GESTURE_DEFAULTS).left.state, 'bad'); assert.equal(verify(p, GESTURE_DEFAULTS).right.state, 'bad');
  allGood(verify(p, calibrate(p)));
  // Dedos anchos (juntos se ven separados) y vistos de punta
  p = person({ joined: 0.62, split: 1.3, two: 1.0 });
  assert.notEqual(verify(p, GESTURE_DEFAULTS).scroll.state, 'good');
  allGood(verify(p, calibrate(p)));
  // Índice y medio cerca durante la pinza
  p = person({ pinchGap: 0.55, fistGap: 0.2 });
  assert.equal(verify(p, GESTURE_DEFAULTS).left.state, 'bad');
  allGood(verify(p, calibrate(p)));
});

test('los límites conservan la histéresis y márgenes razonables', () => {
  for (const o of [{}, { closed: 0.38, wide: 0.7 }, { closed: 0.02, wide: 1.6 }, { joined: 0.1, split: 0.3 }, { ring: 1.27 }]) {
    const c = calibrate(person(o));
    assert.ok(c.pinchOff >= c.pinchOn + 0.049 && c.gapOff >= c.gapOn + 0.049 && c.rightOff >= c.rightOn + 0.049, JSON.stringify(c));
    assert.ok(c.pinchOn >= 0.2 && c.pinchOn <= 0.5); assert.ok(Object.values(c).every(Number.isFinite));
  }
});

test('gestos mal hechos se detectan y dicen qué corregir', () => {
  const p = person();
  assert.match(checkStep('open', p.fist), /Abre/); assert.match(checkStep('pinch', p.open), /pinzas/); assert.match(checkStep('fist', p.open), /puño/);
  assert.match(checkStep('together', p.open), /anular/); assert.match(checkStep('apart', p.together, p), /Separa/); assert.match(checkStep('right', p.open), /toques/);
  assert.match(checkStep('open', p.open.map((s) => ({ ...s, hands: [] }))), /Casi no vi/);
});

test('sin pasos se quedan los valores normales', () => {
  assert.deepEqual(calibrate({}), GESTURE_DEFAULTS); assert.equal(verify({}, GESTURE_DEFAULTS).left.state, 'skipped');
});
