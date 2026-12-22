import test from 'node:test';
import assert from 'node:assert/strict';
import { HandMouse } from '../public/hand-mouse.js';

const cfg = { pinchOn: 0.28, pinchOff: 0.42, zoneSize: 0.5 };
const DT = 40;   // 25 fps, como la webcam
const hand = (x, y, ratio = 0.9, handedness = 'Right') =>
  ({ handedness, pinchRatio: ratio, landmarks: Array.from({ length: 21 }, () => [x, y, 0]) });
function rig() {
  const m = new HandMouse(); let t = 1000;
  // Movimiento continuo hasta (x, y) y quieto al llegar
  const glide = (x, y) => { const [ax, ay] = m.anchor; let r; for (let i = 1; i <= 50; i++) { const k = Math.min(1, i / 15); t += DT; r = m.update([hand(ax + (x - ax) * k, ay + (y - ay) * k)], cfg, t); } return r; };
  return { m, glide, step(h, n = 1) { let r; for (let i = 0; i < n; i++) { t += DT; r = m.update(h ? [].concat(h) : [], cfg, t); } return r; } };
}
const near = (a, b, e = 0.01) => assert.ok(Math.abs(a - b) < e, `${a} ≉ ${b}`);

test('la zona cubre toda la pantalla y el cursor no se sale', () => {
  const { step, glide } = rig();
  let r = step(hand(0.5, 0.5), 10); near(r.x, 0.5); near(r.y, 0.5);
  r = glide(0.25, 0.75); near(r.x, 0); near(r.y, 1);
  r = glide(0.9, 0.1); assert.equal(r.x, 1); assert.equal(r.y, 0);
});

test('pinza = clic, y el cursor no se mueve aunque la mano se desplace al cerrar los dedos', () => {
  const { step } = rig();
  step(hand(0.5, 0.5), 20);
  step(hand(0.502, 0.503, 0.5)); 
  const d = step(hand(0.504, 0.506, 0.2));
  assert.ok(d.down); near(d.x, 0.5, 0.002); near(d.y, 0.5, 0.002);
  const h = step(hand(0.505, 0.506, 0.35));
  assert.ok(h.down, 'histéresis'); assert.equal(h.x, d.x); assert.equal(h.y, d.y);
  const u = step(hand(0.505, 0.506, 0.6));
  assert.equal(u.down, false); near(u.x, d.x, 0.002); near(u.y, d.y, 0.002);
});

test('dos pinzas seguidas caen en el mismo punto (doble clic)', () => {
  const { step } = rig();
  step(hand(0.5, 0.5), 20);
  const a = step(hand(0.5, 0.5, 0.2), 2); step(hand(0.507, 0.503, 0.6), 4);
  const b = step(hand(0.508, 0.505, 0.2));
  assert.ok(a.down && b.down); assert.equal(a.x, b.x); assert.equal(a.y, b.y);
});

test('arrastrar: sigue a la mano sin saltos y suelta al abrir', () => {
  const { step } = rig();
  let r = step(hand(0.4, 0.5), 20); let prev = step(hand(0.4, 0.5, 0.2)).x;
  for (let i = 1; i <= 25; i++) {
    r = step(hand(0.4 + i * 0.008, 0.5, 0.2));
    assert.ok(r.down); assert.ok(r.x - prev < 0.05 && r.x >= prev - 1e-9, `salto ${r.x - prev}`); prev = r.x;
  }
  assert.ok(r.x > 0.8);
  r = step(hand(0.6, 0.5, 0.7)); assert.equal(r.down, false); near(r.x, prev, 0.05);
});

test('una mano que aparece ya cerrada no hace clic', () => {
  const { step } = rig();
  assert.equal(step(hand(0.5, 0.5, 0.1), 10).down, false);
  step(hand(0.5, 0.5, 0.6)); assert.equal(step(hand(0.5, 0.5, 0.1)).down, true);
});

test('un fotograma perdido no suelta; perder la mano sí', () => {
  const { step } = rig();
  step(hand(0.5, 0.5), 5); step(hand(0.5, 0.5, 0.1));
  assert.equal(step(null, 3).down, true);
  assert.equal(step(null, 5), null);
  assert.equal(step(hand(0.5, 0.5, 0.1), 3).down, false);
});

test('sigue la misma mano aunque cambie la etiqueta o aparezca otra', () => {
  const { step } = rig();
  step(hand(0.6, 0.5), 10); step(hand(0.6, 0.5, 0.1));
  const r = step([hand(0.2, 0.2, 0.9, 'Right'), hand(0.6, 0.5, 0.1, 'Left')]);
  assert.equal(r.down, true); near(r.x, 0.5);
});

test('la zona se coloca donde esté la mano y se llega a los cuatro bordes (medido: mano a x=0,80, y=0,69)', () => {
  const { step, glide } = rig();
  let r = step(hand(0.8, 0.69), 10); assert.ok(r.x > 0.5 && r.x < 0.8, String(r.x));   // no queda pegado al borde
  r = glide(0.92, 0.69); near(r.x, 1);
  r = glide(0.42, 0.69); near(r.x, 0);
  r = glide(0.3, 0.69); near(r.x, 0);           // se pasa: la zona acompaña…
  r = glide(0.55, 0.69); near(r.x, 0.5);        // …y volver responde al momento
});

test('el temblor en reposo (±1 px de cámara) queda por debajo de 3 px de una pantalla de 2560', () => {
  const { step } = rig(); step(hand(0.5, 0.5), 20);
  let lo = 1, hi = 0;
  for (let i = 0; i < 200; i++) { const r = step(hand(0.5 + Math.sin(i * 12.9898) / 1280, 0.5)); lo = Math.min(lo, r.x); hi = Math.max(hi, r.x); }
  assert.ok((hi - lo) / 2 * 2560 < 3, `${(hi - lo) / 2 * 2560} px`);
});
