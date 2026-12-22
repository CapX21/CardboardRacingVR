// Seguimiento de manos local (Cardboard Racing VR) — servidor.
//
// Sirve la página que usa la cámara del notebook con MediaPipe Hand Landmarker. Todo corre en tu PC: el vídeo no sale
// del navegador. Ni el modelo ni el motor WASM se descargan de Internet al usarla: se sirven desde esta carpeta.
//
// La página manda los resultados por WebSocket y este servidor los reenvía a quien quiera usarlos:
//   · UDP   127.0.0.1:47721  — un datagrama JSON por fotograma (lo más fácil para el driver de SteamVR / C++)
//   · mouse de Windows: si la página lo activa, por stdin a crvr_hand_mouse.exe (mover el cursor y hacer clic)
//   · WS    ws://127.0.0.1:47720/ws — los clientes que se conecten reciben lo mismo (útil desde otra web o Node)
// Formato: LEEME.md.
//
// Uso: node server.js [--port 47720] [--udp 47721] [--no-open] [--hands-only]

import { createServer } from 'node:http';
import { readFile, stat } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { createSocket } from 'node:dgram';
import { spawn } from 'node:child_process';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { WebSocketServer } from 'ws';

const dir = path.dirname(fileURLToPath(import.meta.url));
const arg = (name, def) => {
  const i = process.argv.indexOf(name);
  return i > 0 && process.argv[i + 1] ? process.argv[i + 1] : def;
};
const PORT = Number(arg('--port', 47720));
const UDP_PORT = Number(arg('--udp', 47721));
const HOST = '127.0.0.1';  // solo este PC: nada escucha en la red

// Rutas públicas → carpetas locales
const roots = {
  '/vendor/': path.join(dir, 'node_modules', '@mediapipe', 'tasks-vision'),
  '/models/': path.join(dir, 'models'),
  '/': path.join(dir, 'public'),
};
const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8', '.wasm': 'application/wasm', '.task': 'application/octet-stream',
  '.json': 'application/json; charset=utf-8', '.png': 'image/png', '.svg': 'image/svg+xml',
};

async function serve(req, res) {
  const url = new URL(req.url, `http://${HOST}`);
  let p = decodeURIComponent(url.pathname);
  if (p === '/') p = '/index.html';
  for (const [prefix, root] of Object.entries(roots)) {
    if (!p.startsWith(prefix)) continue;
    const file = path.join(root, p.slice(prefix.length));
    if (!file.startsWith(root)) break;  // sin "../"
    try {
      if (!(await stat(file)).isFile()) break;
      res.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream', 'Cache-Control': 'no-cache' });
      res.end(await readFile(file));
      return;
    } catch { break; }
  }
  res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
  res.end('No encontrado');
}

const http = createServer((req, res) => serve(req, res).catch(() => { res.writeHead(500); res.end(); }));
// Los navegadores dejan que cualquier web abra un WebSocket a 127.0.0.1. Desde aquí se puede mover el mouse, así que solo
// se acepta nuestra propia página (o programas locales, que no mandan Origin).
const origins = [`http://${HOST}:${PORT}`, `http://localhost:${PORT}`];
const wss = new WebSocketServer({ server: http, path: '/ws', verifyClient: ({ origin }) => !origin || origins.includes(origin) });
wss.on('error', () => {});   // los errores del puerto los trata http.on('error')
const udp = createSocket('udp4');

// --- Mouse de Windows ---
// En el paquete descargable va al lado; en el repositorio, donde lo deja la compilación
const packaged = path.join(dir, 'crvr_hand_mouse.exe');
const helperExe = arg('--mouse-exe', existsSync(packaged) ? packaged : path.join(dir, '..', '..', 'build', 'windows', 'hand-tracking', 'Release', 'crvr_hand_mouse.exe'));
let helper = null, helperState = 'missing', mouseOn = false;
const tellPage = (obj) => { if (producer?.readyState === 1) producer.send(JSON.stringify(obj)); };
const setHelperState = (state) => { if (state !== helperState) { helperState = state; tellPage({ type: 'mouseHelper', state }); } };
const toHelper = (line) => { if (helper?.stdin.writable) helper.stdin.write(line + '\n'); };
function startHelper() {
  const p = spawn(helperExe, [], { stdio: ['pipe', 'pipe', 'ignore'], windowsHide: true });
  p.on('error', () => { helper = null; console.log('[mouse] no está compilado crvr_hand_mouse.exe: el mouse con la mano no funcionará'); setHelperState('missing'); });
  p.on('exit', () => { if (helper === p) { helper = null; setHelperState('missing'); setTimeout(startHelper, 2000); } });
  p.stdin.on('error', () => {});
  let buf = '';
  p.stdout.on('data', (d) => {
    buf += d;
    const lines = buf.split(/\r?\n/); buf = lines.pop();
    for (const l of lines) {
      if (l.startsWith('ready')) { setHelperState('ready'); if (l.includes('nohotkey')) console.log('[mouse] Ctrl+Alt+H lo usa otro programa'); if (mouseOn) toHelper('on'); }
      else if (l === 'hotkey') tellPage({ type: 'toggleMouse' });
      else if (l === 'blocked') { setHelperState('blocked'); setTimeout(() => { if (helperState === 'blocked') setHelperState('ready'); }, 2000); }
    }
  });
  helper = p;
}
function setMouseOn(on) {
  if (on === mouseOn) return;
  mouseOn = on;
  toHelper(on ? 'on' : 'off');
  console.log(`[mouse] ${on ? 'la mano mueve el mouse (Ctrl+Alt+H para parar)' : 'desactivado'}`);
}
// Devuelve true si el mensaje era del mouse (no se reenvía a nadie).
function handleMouse(text) {
  if (!text.startsWith('{"type":"mouse')) return false;
  try {
    const m = JSON.parse(text);
    if (m.type === 'mouseMode') setMouseOn(m.on === true);
    else if (mouseOn && Number.isFinite(m.x) && Number.isFinite(m.y)) {
      toHelper(`m ${m.x} ${m.y} ${m.down === true ? 1 : 0}`);
      if (m.right === true) toHelper('r');
      if (Number.isInteger(m.wheel) && m.wheel) toHelper(`w ${m.wheel}`);
    } else if (mouseOn) toHelper('n');
  } catch {}
  return true;
}

let producer = null;   // la página con la cámara
let messages = 0, lastLog = Date.now(), lastHands = '', lastHead = '';
const BUILD = String(Date.now());   // cambia en cada arranque: las páginas abiertas se recargan con la versión nueva
const PAGE_VERSION = 3;            // páginas más antiguas (sin mouse) se rechazan sin echar a la actual

wss.on('connection', (ws, req) => {
  const role = new URL(req.url, `http://${HOST}`).searchParams.get('role');
  if (role === 'tracker') {
    const v = Number(new URL(req.url, `http://${HOST}`).searchParams.get('v') || 1);
    if (v < PAGE_VERSION) { ws.close(4002, 'página antigua: ciérrala o recárgala'); return; }
    if (producer) producer.close(4000, 'otra página de seguimiento tomó el relevo');
    ws.send(JSON.stringify({ type: 'hello', v: 1, build: BUILD }));
    ws.send(JSON.stringify({ type: 'mouseHelper', state: helperState }));
    producer = ws;
    console.log('[manos] página de seguimiento conectada');
    ws.on('close', () => { if (producer === ws) { producer = null; setMouseOn(false); console.log('[manos] página de seguimiento desconectada'); } });
    ws.on('message', (data) => {
      const text = data.toString();
      if (ws !== producer || handleMouse(text)) return;
      // Con el mouse activo las manos no llegan al driver: si no, cada pinza sería también el gatillo en SteamVR.
      if (!(mouseOn && /^\{"type":"(hands|pinch)"/.test(text))) udp.send(text, UDP_PORT, HOST);
      for (const c of wss.clients) if (c !== ws && c.readyState === 1) c.send(text);
      messages++;
      try {
        if (text.startsWith('{"type":"hands"')) { const m = JSON.parse(text); lastHands = `${m.fps} fps, manos: ${m.hands.length}${m.pinch ? ', pinza' : ''}`; }
        else if (text.startsWith('{"type":"head"')) { const m = JSON.parse(text); lastHead = m.present ? `cabeza a ${m.z.toFixed(2)} m` : 'cabeza: no se ve'; }
      } catch {}
      if (Date.now() - lastLog > 5000) {
        console.log(`[manos] ${messages} mensajes en 5 s · ${[lastHands, lastHead].filter(Boolean).join(' · ')}`);
        lastHands = lastHead = '';
        messages = 0;
        lastLog = Date.now();
      }
    });
  } else {
    ws.send(JSON.stringify({ type: 'hello', v: 1, tracker: !!producer }));
  }
});

const URL_PAGE = `http://${HOST}:${PORT}/${process.argv.includes('--hands-only') ? '?manos' : ''}`;

// Chrome (o Edge, que viene con Windows) en una ventana tipo app; si no están, el navegador por defecto.
function openWindow(url) {
  if (process.argv.includes('--no-open')) return;
  const chrome = [['Google', 'Chrome', 'Application', 'chrome.exe'], ['Microsoft', 'Edge', 'Application', 'msedge.exe']].flatMap((exe) =>
    [process.env['ProgramFiles'], process.env['ProgramFiles(x86)'], process.env['LOCALAPPDATA']].filter(Boolean).map((b) => path.join(b, ...exe)));
  Promise.all(chrome.map((c) => stat(c).then(() => c, () => null))).then((found) => {
    const exe = found.find(Boolean);
    if (exe) spawn(exe, [`--app=${url}`], { detached: true, stdio: 'ignore' }).unref();
    else spawn('cmd', ['/c', 'start', '', url], { detached: true, stdio: 'ignore' }).unref();
  });
}

http.listen(PORT, HOST, () => {
  console.log(`[manos] página: ${URL_PAGE}`);
  console.log(`[manos] salida: UDP ${HOST}:${UDP_PORT} y ws://${HOST}:${PORT}/ws`);
  startHelper();
  openWindow(URL_PAGE);
});
http.on('error', async (e) => {
  if (e.code === 'EADDRINUSE') {
    // Ya está abierta (p. ej. doble clic en el acceso directo): si es esta app, solo se abre otra ventana. La nueva
    // toma el relevo y la anterior se detiene sola.
    try {
      const r = await fetch(URL_PAGE);
      if (/RealityDesk|Cardboard Racing VR/.test(await r.text())) {
        console.log(`[manos] ya estaba abierta en ${URL_PAGE}: abro la ventana`);
        openWindow(URL_PAGE);
        setTimeout(() => process.exit(0), 500);
        return;
      }
    } catch {}
    console.error(`[manos] el puerto ${PORT} está ocupado por otro programa`);
  } else console.error(e);
  process.exit(1);
});
