// Crea el ZIP de "RealityDesk Manos" para quien no tiene Node ni compilador.
//   node release/package.mjs --version 0.1.0-beta.1 --node <carpeta con node.exe y LICENSE> [--exe crvr_hand_mouse.exe] [--out carpeta]
// Solo entran los archivos de esta lista, y al final se comprueba que no haya fotos ni datos del PC donde se crea.
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { writeIcon } from './icon.mjs';

const src = path.join(path.dirname(fileURLToPath(import.meta.url)), '..'), repo = path.join(src, '..', '..');
const arg = (n, d) => { const i = process.argv.indexOf(n); return i > 0 ? process.argv[i + 1] : d; };
const version = arg('--version'), nodeDir = arg('--node');
if (!/^\d+\.\d+\.\d+[\w.-]*$/.test(version || '') || !nodeDir) { console.error('Faltan --version y --node'); process.exit(1); }
const exe = arg('--exe', path.join(repo, 'build', 'windows', 'hand-tracking', 'Release', 'crvr_hand_mouse.exe'));
const out = path.resolve(arg('--out', path.join(repo, 'build', 'release')));
const name = `RealityDesk-Manos-${version}-win-x64`, root = path.join(out, name), app = path.join(root, 'app');

rmSync(root, { recursive: true, force: true });
const put = (from, to) => { mkdirSync(path.dirname(to), { recursive: true }); cpSync(from, to, { recursive: true }); };
const text = (from, to) => { mkdirSync(path.dirname(to), { recursive: true }); writeFileSync(to, readFileSync(from, 'utf8').replaceAll('@VERSION@', version).replace(/\r?\n/g, '\r\n')); };

text(path.join(src, 'release', 'RealityDesk Manos.cmd'), path.join(root, 'RealityDesk Manos.cmd'));
text(path.join(src, 'release', 'LEEME.txt'), path.join(root, 'LEEME - README.txt'));
for (const f of ['server.js', 'package.json', 'public', 'models']) put(path.join(src, f), path.join(app, f));
for (const f of ['package.json', 'index.js', 'wrapper.mjs', 'LICENSE', 'lib']) put(path.join(src, 'node_modules/ws', f), path.join(app, 'node_modules/ws', f));
for (const f of ['package.json', 'vision_bundle.mjs', 'wasm/vision_wasm_internal.js', 'wasm/vision_wasm_internal.wasm']) put(path.join(src, 'node_modules/@mediapipe/tasks-vision', f), path.join(app, 'node_modules/@mediapipe/tasks-vision', f));
put(exe, path.join(app, 'crvr_hand_mouse.exe'));
writeIcon(path.join(root, 'icon.ico'));
put(path.join(nodeDir, 'node.exe'), path.join(app, 'node.exe'));
put(path.join(repo, 'LICENSE'), path.join(root, 'licenses', 'RealityDesk - MIT.txt'));
put(path.join(src, 'licenses', 'Apache-2.0.txt'), path.join(root, 'licenses', 'MediaPipe - Apache-2.0.txt'));
put(path.join(src, 'node_modules/ws/LICENSE'), path.join(root, 'licenses', 'ws - MIT.txt'));
const nodeLicense = path.join(nodeDir, 'LICENSE');
if (existsSync(nodeLicense)) put(nodeLicense, path.join(root, 'licenses', 'Node.js.txt'));
else if (process.argv.includes('--local-test')) console.warn('AVISO: falta la licencia de Node.js. Este ZIP es solo para probar, no para publicar.');
else throw new Error(`Falta ${nodeLicense}: no se puede distribuir node.exe sin su licencia`);

// --- Privacidad ---
const files = readdirSync(root, { recursive: true, withFileTypes: true }).filter((f) => f.isFile()).map((f) => path.join(f.parentPath, f.name));
const own = [os.userInfo().username, os.hostname(), ...(arg('--private', '').split(',').filter(Boolean))].filter((w) => w.length > 3);
const problems = [];
for (const f of files) {
  const rel = path.relative(root, f);
  if (/\.(png|jpe?g|gif|webp|bmp|heic|mp4|mov|webm|mkv|avi|log|env|pdb)$/i.test(f)) problems.push(`${rel}: imagen, vídeo o registro`);
  if (path.basename(f) === 'node.exe') continue;   // binario oficial
  const b = readFileSync(f), views = [b.toString('latin1').toLowerCase(), b.toString('utf16le').toLowerCase()];
  for (const w of own) if (views.some((v) => v.includes(w.toLowerCase()))) problems.push(`${rel}: contiene un dato de este PC`);
  if (views.some((v) => /[a-z]:\\users\\[a-z]/.test(v))) problems.push(`${rel}: contiene una ruta de usuario`);
}
if (problems.length) { console.error('NO SE CREA EL ZIP:\n' + problems.join('\n')); process.exit(1); }

const zip = path.join(out, `${name}.zip`);
rmSync(zip, { force: true });
execFileSync(path.join(process.env.SystemRoot, 'System32', 'tar.exe'), ['-a', '-cf', zip, '-C', out, name]);
const sha = createHash('sha256').update(readFileSync(zip)).digest('hex');
console.log(`${zip}\n${files.length} archivos, ${(statSync(zip).size / 1e6).toFixed(1)} MB, sin fotos ni datos personales\nSHA-256 ${sha}`);
