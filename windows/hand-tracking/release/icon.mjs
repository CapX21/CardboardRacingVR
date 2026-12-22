// Dibuja el icono (una mano haciendo la pinza) y lo guarda como .ico. Uso: node release/icon.mjs salida.ico
import { writeFileSync } from 'node:fs';

const W = [232, 234, 240], Y = [255, 204, 51], BG = [24, 27, 34];
const seg = (x, y, a, b, c, d) => { const k = Math.min(1, Math.max(0, ((x - a) * (c - a) + (y - b) * (d - b)) / ((c - a) ** 2 + (d - b) ** 2))); return Math.hypot(x - a - k * (c - a), y - b - k * (d - b)); };
const box = (x, y, l, t, r, b, q) => { const dx = Math.max(l + q - x, 0, x - r + q), dy = Math.max(t + q - y, 0, y - b + q); return Math.hypot(dx, dy) - q; };
function color(x, y) {   // lienzo de 100 × 100
  if (box(x, y, 2, 2, 98, 98, 22) > 0) return null;
  if (seg(x, y, 34, 66, 20, 40) < 6 || seg(x, y, 40, 52, 24, 36) < 6) return Y;
  if (box(x, y, 34, 50, 80, 86, 13) < 0 || seg(x, y, 51, 54, 50, 20) < 5.5 || seg(x, y, 62, 54, 64, 22) < 5.5 || seg(x, y, 73, 58, 78, 32) < 5.5) return W;
  return BG;
}
function image(n) {
  const px = Buffer.alloc(n * n * 4), K = 4;
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) {
    let s = [0, 0, 0], a = 0;
    for (let i = 0; i < K * K; i++) { const c = color((x + (i % K + 0.5) / K) * 100 / n, (y + (Math.floor(i / K) + 0.5) / K) * 100 / n); if (c) { a++; s = s.map((v, k) => v + c[k]); } }
    if (a) px.set([s[2] / a, s[1] / a, s[0] / a, a * 255 / (K * K)].map(Math.round), ((n - 1 - y) * n + x) * 4);
  }
  const h = Buffer.alloc(40); h.writeUInt32LE(40, 0); h.writeInt32LE(n, 4); h.writeInt32LE(n * 2, 8); h.writeUInt16LE(1, 12); h.writeUInt16LE(32, 14);
  return Buffer.concat([h, px, Buffer.alloc(Math.ceil(n / 32) * 4 * n)]);
}
export function writeIcon(file) {
  const sizes = [16, 24, 32, 48, 64, 256], imgs = sizes.map(image), dir = Buffer.alloc(6 + 16 * sizes.length);
  dir.writeUInt16LE(1, 2); dir.writeUInt16LE(sizes.length, 4);
  let at = dir.length;
  sizes.forEach((n, i) => { const o = 6 + 16 * i; dir[o] = dir[o + 1] = n % 256; dir.writeUInt16LE(1, o + 4); dir.writeUInt16LE(32, o + 6); dir.writeUInt32LE(imgs[i].length, o + 8); dir.writeUInt32LE(at, o + 12); at += imgs[i].length; });
  writeFileSync(file, Buffer.concat([dir, ...imgs]));
}
if (process.argv[1]?.endsWith('icon.mjs')) writeIcon(process.argv[2]);
