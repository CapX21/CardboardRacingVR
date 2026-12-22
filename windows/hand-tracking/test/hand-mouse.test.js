import test from 'node:test';
import assert from 'node:assert/strict';
import { HandMouse } from '../public/hand-mouse.js';

const cfg = { pinchOn: 0.28, pinchOff: 0.42, zoneSize: 0.5, aspect: 1 };
const DT = 40;   // 25 fps, como la webcam
const hand = (x, y, ratio = 0.9, handedness = 'Right', { folded = [], pinkyTouch = false, gap = 0.8 } = {}) =>
{
  // Mano esquemática (aspecto 1): dedos estirados hacia arriba; (x, y) es la base de índice y medio
  const lm = Array.from({ length: 21 }, () => [x, y, 0]);
  lm[0] = [x, y + 0.2, 0]; lm[17] = [x + 0.1, y, 0]; lm[4] = [x - 0.15, y, 0];
  [[6, 8], [10, 12], [14, 16], [18, 20]].forEach(([pip, tip], i) => { lm[pip] = [x + i * 0.02, y - 0.05, 0]; lm[tip] = [x + i * 0.02, y - (folded.includes(i) ? -0.05 : 0.15), 0]; });
  lm[8][0] = lm[12][0] - gap * 0.1;   // separación de las puntas / ancho de la palma
  if (pinkyTouch) lm[20] = [lm[4][0] + 0.02, lm[4][1], 0];
  return { handedness, pinchRatio: ratio, landmarks: lm };
};
const two = (x, y) => hand(x, y, 0.9, 'Right', { folded: [2, 3], gap: 0.2 });
const apart = (x, y) => hand(x, y, 0.9, 'Right', { folded: [2, 3], gap: 1 });
const pinky = (x, y, o = {}) => hand(x, y, o.ratio ?? 0.9, 'Right', { pinkyTouch: true, ...o });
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

// Mueve la mano con el gesto dado y suma la rueda por sentido
function swipe(k, pose, from, to, v = 0.02) {
  let y = from, up = 0, down = 0, r;
  while (Math.abs(to - y) > 1e-9) { y += Math.max(-v, Math.min(v, to - y)); r = k.step(pose(0.5, y)); assert.equal(Math.abs(r.wheel % 40), 0); if (r.wheel > 0) up += r.wheel; else down += r.wheel; }
  return { up, down, r };
}

test('dedos juntos mueven la página y separados no, en los dos sentidos y con el cursor quieto', () => {
  const k = rig(), c = k.step(hand(0.5, 0.5), 20); k.step(apart(0.5, 0.5), 5);
  for (let i = 0; i < 3; i++) {
    k.step(two(0.5, 0.5), 2);
    const a = swipe(k, two, 0.5, 0.75); assert.ok(a.down < -300, String(a.down)); assert.equal(a.up, 0);
    k.step(apart(0.5, 0.75), 2);
    const b = swipe(k, apart, 0.75, 0.5); assert.equal(b.up, 0); assert.equal(b.down, 0); assert.equal(b.r.x, c.x); assert.equal(b.r.y, c.y);
  }
  k.step(two(0.5, 0.5), 2);   // cambio de sentido inmediato, sin esperar
  const u = swipe(k, two, 0.5, 0.25); assert.ok(u.up > 300, String(u.up)); assert.equal(u.down, 0);
});

test('el rebote al final de una pasada no retrocede; invertir de verdad sin separar los dedos sí', () => {
  const k = rig(); k.step(hand(0.5, 0.5), 10); k.step(two(0.5, 0.4), 5); swipe(k, two, 0.4, 0.8);
  assert.equal(swipe(k, two, 0.8, 0.72).up, 0);
  assert.ok(swipe(k, two, 0.72, 0.4).up > 300);
});

test('mover la mano abierta con índice y medio pegados no es scroll', () => {
  const k = rig(); k.step(hand(0.5, 0.5), 10);
  const r = swipe(k, (x, y) => hand(x, y, 0.9, 'Right', { gap: 0.2 }), 0.5, 0.7); assert.equal(r.down, 0); assert.ok(r.r.y > 0.6);
});

test('la pinza vale con los otros dedos doblados', () => {
  const k = rig(); k.step(hand(0.5, 0.5, 0.9, 'Right', { folded: [1, 2, 3], gap: 1.7 }), 10);
  assert.equal(k.step(hand(0.5, 0.5, 0.2, 'Right', { folded: [1, 2, 3], gap: 1.2 })).down, true);
});

test('dos dedos quietos no hacen scroll', () => {
  const { step } = rig(); step(hand(0.5, 0.5), 10); step(two(0.5, 0.5), 10); let sum = 0;
  for (let i = 0; i < 100; i++) sum += Math.abs(step(two(0.5, 0.5 + 3 * Math.sin(i * 12.9898) / 720)).wheel);
  assert.equal(sum, 0);
});

test('pulgar con meñique = un solo clic derecho por gesto, sin clic izquierdo', () => {
  const { step } = rig(); const c = step(hand(0.5, 0.5), 20); let n = 0, r;
  for (let i = 0; i < 15; i++) { r = step(pinky(0.5, 0.5)); n += r.right; assert.equal(r.down, false); near(r.x, c.x, 0.01); }
  assert.equal(n, 1);
  step(hand(0.5, 0.5), 5); for (let i = 0; i < 5; i++) n += step(pinky(0.5, 0.5)).right;
  assert.equal(n, 2);
});

test('cerrar el puño no hace clic izquierdo', () => {
  const { step } = rig(); step(hand(0.5, 0.5), 10);
  assert.equal(step(hand(0.5, 0.5, 0.2, 'Right', { folded: [0, 1, 2, 3], gap: 0.3 }), 5).down, false);
});

test('ni el puño ni los dos dedos con el pulgar sobre el meñique dan clic derecho', () => {
  const { step } = rig(); step(hand(0.5, 0.5), 10);
  for (let i = 0; i < 10; i++) assert.equal(step(pinky(0.5, 0.5, { ratio: 0.2, folded: [0, 1, 2, 3] })).right, false);
  step(hand(0.5, 0.5), 5);
  for (let i = 0; i < 10; i++) { const h = two(0.5, 0.5); h.landmarks[4] = [...h.landmarks[20]]; assert.equal(step(h).right, false); }
});

test('formar o deshacer los dos dedos con el pulgar cerca del índice no hace clic', () => {
  const { step } = rig(); step(hand(0.5, 0.5), 10);
  assert.equal(step(hand(0.5, 0.5, 0.2, 'Right', { folded: [2, 3], gap: 0.3 })).down, false);
});

test('salir de cámara y volver a entrar no mueve el cursor', () => {
  const k = rig(); k.step(hand(0.5, 0.5), 10); const c = k.step(hand(0.55, 0.45), 30);
  for (let i = 0; i < 3; i++) {
    k.step(null, 15); let r;
    for (const y of [0.7, 0.62, 0.55, 0.5, 0.47, 0.46, 0.46]) r = k.step(two(0.5, y));
    near(r.x, c.x, 0.02); near(r.y, c.y, 0.02);
    const a = swipe(k, two, 0.46, 0.8); assert.ok(a.down < -300); assert.equal(a.up, 0);
  }
});
