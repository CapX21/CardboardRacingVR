// Seguimiento de manos y de la cabeza con MediaPipe (Hand Landmarker y Pose Landmarker), 100 % local: modelos y WASM
// los sirve server.js y el vídeo no sale de este PC.
import { FilesetResolver, HandLandmarker, PoseLandmarker } from '/vendor/vision_bundle.mjs';
import { GESTURE_DEFAULTS, HandMouse, OneEuro } from '/hand-mouse.js';
import { setupCalibration } from '/calibration-ui.js';

const PAGE_VERSION = 3;   // el servidor rechaza páginas más antiguas que sigan abiertas
const $ = (id) => document.getElementById(id);
const video = $('video'), canvas = $('overlay'), ctx = canvas.getContext('2d');
const cfg = {
  mirror: true,          // corrige el espejo: x crece hacia TU derecha (como en un espejo, que es lo natural)
  numHands: 2,
  pinchOn: 0.32,         // distancia pulgar–índice / tamaño de la palma para activar la pinza…
  pinchOff: 0.48,        // …y para soltarla (histéresis: no parpadea en el límite)
  smoothing: true,
  hands: true,           // seguir las manos
  mouse: false,          // las manos mueven el mouse de Windows en vez de ser el mando de SteamVR
  scrollSpeed: 1,        // velocidad del scroll con dos dedos
  scrollInvert: false,   // scroll al revés (como en una pantalla táctil)
  zoneSize: 0.4,         // parte de la imagen que equivale a la pantalla entera (menor = menos recorrido, más rápido)
  head: true,            // seguir la posición de la cabeza (inclinarte y acercarte en el visor)
  headGain: 1.0,         // multiplica el desplazamiento lateral y vertical de la cabeza
  depthGain: 1.0,        // multiplica el desplazamiento hacia delante y hacia atrás (0 = sin profundidad)
  hfov: 70,              // campo de visión horizontal de la cámara, en grados (webcams de portátil: 65–80)
};
// El paquete solo de gestos abre la página con ?manos: sin seguir la cabeza de entrada
if (new URLSearchParams(location.search).has('manos')) cfg.head = false;
try { Object.assign(cfg, JSON.parse(localStorage.getItem('crvr.hands') || '{}')); } catch {}
// Umbral por defecto anterior: medido con la webcam, dejaba fuera pinzas de verdad
if (cfg.pinchOn === 0.28) { cfg.pinchOn = 0.32; cfg.pinchOff = 0.48; }
const save = () => { try { localStorage.setItem('crvr.hands', JSON.stringify(cfg)); } catch {} };

// --- Conexión con el servidor local (que reenvía por UDP y WebSocket) ---
let helper = '', ws = null, wsOk = false, stopped = false, serverBuild = null;
function connect() {
  ws = new WebSocket(`ws://${location.host}/ws?role=tracker&v=${PAGE_VERSION}`);
  ws.onopen = () => { wsOk = true; sendMouseMode(); };
  ws.onmessage = (e) => {
    try {
      const m = JSON.parse(e.data);
      // El servidor se reinició con otra versión: se recarga la página para usar la nueva.
      if (m.type === 'hello' && m.build) { if (serverBuild && m.build !== serverBuild) location.reload(); serverBuild = m.build; }
      if (m.type === 'toggleMouse') setMouse(!cfg.mouse);   // Ctrl+Alt+H
      if (m.type === 'mouseHelper') { helper = m.state; }
    } catch {}
  };
  ws.onclose = (e) => {
    wsOk = false;
    if (e.code === 4000) { stop('Otra ventana de seguimiento tomó el relevo. Puedes cerrar esta.'); return; }
    if (!stopped) setTimeout(connect, 1000);
  };
  ws.onerror = () => {};
}
connect();
const send = (obj) => { if (wsOk && ws.readyState === 1) ws.send(JSON.stringify(obj)); };

// --- Mouse con la mano ---
const handMouse = new HandMouse();
let mouseOut = null, calibrating = false;
function sendMouseMode() { handMouse.reset(); mouseOut = null; send({ type: 'mouseMode', on: cfg.hands && cfg.mouse && !calibrating }); }
function setMouse(on) { cfg.mouse = on; $('useMouse').checked = on; if (on) { cfg.hands = true; $('useHands').checked = true; } save(); sendMouseMode(); }

// Deja la cámara libre para la otra ventana.
function stop(text) {
  stopped = true;
  try { video.srcObject?.getTracks().forEach((t) => t.stop()); } catch {}
  setStatus(text);
}

// --- Manos ---
const handStates = {};
function handState(label) {
  return (handStates[label] ??= { fx: new OneEuro(), fy: new OneEuro(), pinch: false });
}
const HAND_LINKS = [[0,1],[1,2],[2,3],[3,4],[0,5],[5,6],[6,7],[7,8],[5,9],[9,10],[10,11],[11,12],
  [9,13],[13,14],[14,15],[15,16],[13,17],[0,17],[17,18],[18,19],[19,20]];

function releaseHands(keep = []) {
  // Manos que desaparecen: se suelta su pinza (evento) y se reinicia su filtro.
  for (const [label, st] of Object.entries(handStates)) {
    if (keep.includes(label)) continue;
    if (st.lastSent) send({ type: 'pinch', v: 1, t: Date.now(), hand: label, state: false, x: null, y: null });
    delete handStates[label];
  }
}

function trackHands(source, now, w, h) {
  const res = handLm.detectForVideo(source, now);
  const hands = [];
  for (let i = 0; i < res.landmarks.length; i++) {
    const lm = res.landmarks[i];
    const cat = res.handedness[i]?.[0];
    // Con esta cámara la etiqueta de MediaPipe ya coincide con tu mano real (comprobado: invertirla la dejaba al revés).
    const handedness = cat ? cat.categoryName : 'Unknown';
    const pts = lm.map((p) => [cfg.mirror ? 1 - p.x : p.x, p.y, p.z]);
    // Pinza: distancia 3D pulgar (4) – índice (8) relativa al tamaño de la palma (muñeca 0 – base del medio 9), en
    // píxeles para que no influya la relación de aspecto. Así no depende de lo lejos que esté la mano de la cámara.
    const d = (a, b) => Math.hypot((lm[a].x - lm[b].x) * w, (lm[a].y - lm[b].y) * h, (lm[a].z - lm[b].z) * w);
    const ratio = d(4, 8) / Math.max(1e-6, d(0, 9));
    const st = handState(handedness);
    st.pinch = st.pinch ? ratio < cfg.pinchOff : ratio < cfg.pinchOn;
    const strength = Math.min(1, Math.max(0, (cfg.pinchOff * 1.6 - ratio) / (cfg.pinchOff * 1.6 - cfg.pinchOn * 0.5)));
    let ix = pts[8][0], iy = pts[8][1];
    if (cfg.smoothing) { ix = st.fx.filter(ix, now); iy = st.fy.filter(iy, now); }
    const hand = {
      handedness, score: +(cat?.score ?? 0).toFixed(3),
      indexTip: { x: +ix.toFixed(4), y: +iy.toFixed(4) },
      pinch: st.pinch, pinchStrength: +strength.toFixed(3), pinchRatio: +ratio.toFixed(3),
      landmarks: pts.map((p) => p.map((v) => +v.toFixed(4))),
    };
    hands.push(hand);
    if (st.pinch !== st.lastSent) {
      st.lastSent = st.pinch;
      send({ type: 'pinch', v: 1, t: Date.now(), hand: handedness, state: st.pinch, x: hand.indexTip.x, y: hand.indexTip.y });
    }
  }
  releaseHands(hands.map((x) => x.handedness));
  // Mano principal: la derecha si está; si no, la primera.
  const main = hands.find((x) => x.handedness === 'Right') || hands[0] || null;
  const msg = {
    type: 'hands', v: 1, t: Date.now(), frame, fps, mirrored: cfg.mirror, width: w, height: h,
    indexTip: main ? main.indexTip : null, pinch: main ? main.pinch : false,
    pinchStrength: main ? main.pinchStrength : 0, hand: main ? main.handedness : null,
    hands,
  };
  send(msg);
  if (cfg.mouse && !calibrating) {
    mouseOut = handMouse.update(hands, { ...cfg, aspect: h / w }, now);
    send(mouseOut ? { type: 'mouse', x: +mouseOut.x.toFixed(5), y: +mouseOut.y.toFixed(5), down: mouseOut.down, right: mouseOut.right, wheel: mouseOut.wheel } : { type: 'mouse', x: null });
  }
  window.dispatchEvent(new CustomEvent('crvr-hands', { detail: msg }));
  window.__crvrHands = msg;
  return { hands, main };
}

// --- Cabeza ---
// La red de pose da el cuerpo en 3D métrico (origen entre las caderas, ejes de la cámara) y en la imagen. Se busca la
// traslación T que mejor proyecta los puntos 3D sobre los de la imagen (mínimos cuadrados lineales con el modelo de
// cámara estenopeica): la profundidad sale del tamaño de cabeza y hombros juntos, y girar la cabeza o los hombros no
// se confunde con acercarse, porque el modelo 3D ya gira con ellos.
const HEAD_POINTS = [0, 2, 5, 7, 8, 9, 10];   // nariz, ojos, orejas y boca: centro de la cabeza aunque el visor tape los ojos
const FIT_POINTS = 13;                        // cabeza (0–10) y hombros (11–12): casi siempre a la vista sentado al volante
const BODY_LINKS = [[11,12],[11,13],[13,15],[12,14],[14,16],[11,23],[12,24],[23,24],[0,2],[0,5],[2,7],[5,8],[9,10]];
const headF = { x: new OneEuro(1.0, 8), y: new OneEuro(1.0, 8), z: new OneEuro(0.6, 4) };
let zeroCount = 0, headZero = null, headLost = 0;

function det3(m) {
  return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
}

function solveHead(lm, wl, w, h) {
  const f = (w / 2) / Math.tan(cfg.hfov * Math.PI / 360);   // distancia focal en píxeles
  const A = [0, 0, 0, 0, 0, 0, 0, 0, 0], b = [0, 0, 0];
  const add = (r, rhs, wt) => {
    for (let i = 0; i < 3; i++) { b[i] += wt * r[i] * rhs; for (let j = 0; j < 3; j++) A[i * 3 + j] += wt * r[i] * r[j]; }
  };
  let n = 0;
  for (let i = 0; i < FIT_POINTS; i++) {
    const vis = lm[i].visibility ?? 1;
    if (vis < 0.3) continue;
    // Punto de cámara P = W + T; su proyección (a, c) = (Px/Pz, Py/Pz) → Tx − a·Tz = a·Wz − Wx (y lo mismo en y).
    const a = (lm[i].x - 0.5) * w / f, c = (lm[i].y - 0.5) * h / f, W = wl[i];
    add([1, 0, -a], a * W.z - W.x, vis);
    add([0, 1, -c], c * W.z - W.y, vis);
    n++;
  }
  if (n < 6) return null;
  const d = det3(A);
  if (Math.abs(d) < 1e-9) return null;
  const T = [0, 1, 2].map((k) => det3(A.map((v, idx) => (idx % 3 === k ? b[Math.floor(idx / 3)] : v))) / d);
  if (!(T[2] > 0.2 && T[2] < 4)) return null;
  let hx = 0, hy = 0, hz = 0;
  for (const i of HEAD_POINTS) { hx += wl[i].x; hy += wl[i].y; hz += wl[i].z; }
  const k = HEAD_POINTS.length;
  return [hx / k + T[0], hy / k + T[1], hz / k + T[2]];   // cámara: x a la derecha de la imagen, y abajo, z hacia ti
}

function trackHead(source, now, w, h) {
  const res = poseLm.detectForVideo(source, now);
  const lm = res.landmarks?.[0], wl = res.worldLandmarks?.[0];
  const H = lm && wl ? solveHead(lm, wl, w, h) : null;
  if (!H) {
    headF.x.reset(); headF.y.reset(); headF.z.reset();
    headLost++;
    send({ type: 'head', v: 1, t: Date.now(), frame, fps, present: false, zero: zeroCount });
    return { lm: lm || null, head: null };
  }
  // Tu marco: x hacia tu derecha (la imagen cruda está reflejada respecto a ti), y arriba, z distancia a la cámara.
  const x = headF.x.filter((cfg.mirror ? -H[0] : H[0]) * cfg.headGain, now);
  const y = headF.y.filter(-H[1] * cfg.headGain, now);
  const z = headF.z.filter(H[2] * cfg.depthGain, now);
  const conf = HEAD_POINTS.reduce((s, i) => s + (lm[i].visibility ?? 1), 0) / HEAD_POINTS.length;
  send({ type: 'head', v: 1, t: Date.now(), frame, fps, present: true, x: +x.toFixed(4), y: +y.toFixed(4), z: +z.toFixed(4),
    zero: zeroCount, conf: +conf.toFixed(2) });
  window.__crvrHead = { x, y, z, dist: H[2], conf, zero: zeroCount, t: Date.now() };
  if (!headZero) headZero = { x, y, z };
  headLost = 0;
  return { lm, head: { x, y, z, dist: H[2], rel: { x: x - headZero.x, y: y - headZero.y, z: z - headZero.z } } };
}

function setZero() { zeroCount++; headZero = null; }

// --- Bucle ---
let handLm = null, poseLm = null, frame = 0, fps = 0, fpsCount = 0, fpsT = performance.now(), lastVideoTime = -1;

async function init() {
  setStatus('Cargando los modelos (locales)…');
  const files = await FilesetResolver.forVisionTasks('/vendor/wasm');
  const handOpts = (delegate) => ({
    baseOptions: { modelAssetPath: '/models/hand_landmarker.task', delegate },
    runningMode: 'VIDEO', numHands: cfg.numHands,
    minHandDetectionConfidence: 0.5, minHandPresenceConfidence: 0.5, minTrackingConfidence: 0.5,
  });
  const poseOpts = (delegate) => ({
    baseOptions: { modelAssetPath: '/models/pose_landmarker_full.task', delegate },
    runningMode: 'VIDEO', numPoses: 1, outputSegmentationMasks: false,
    minPoseDetectionConfidence: 0.5, minPosePresenceConfidence: 0.5, minTrackingConfidence: 0.5,
  });
  let delegate = 'GPU';
  try { handLm = await HandLandmarker.createFromOptions(files, handOpts('GPU')); }
  catch (e) { console.warn('GPU no disponible, uso CPU', e); delegate = 'CPU'; handLm = await HandLandmarker.createFromOptions(files, handOpts('CPU')); }
  poseLm = await PoseLandmarker.createFromOptions(files, poseOpts(delegate));
  $('delegate').textContent = delegate;

  setStatus('Pidiendo la cámara…');
  const stream = await navigator.mediaDevices.getUserMedia({ video: { width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 60 }, facingMode: 'user' }, audio: false });
  video.srcObject = stream;
  await video.play();
  const track = stream.getVideoTracks()[0];
  const s = track.getSettings();
  $('camera').textContent = `${track.label || 'cámara'} · ${s.width}×${s.height} @ ${Math.round(s.frameRate || 0)} fps`;
  if (!stopped) setStatus('');
  if (window.MediaStreamTrackProcessor) loopTrack(track).catch((e) => { console.error(e); if (!stopped) setStatus('La cámara se detuvo: recarga la página.'); });
  else (video.requestVideoFrameCallback ? loopVfc : loopRaf)();
}

// Lee los fotogramas directamente de la cámara: Chrome deja de avisar de los del <video> cuando otra ventana tapa esta
// o está minimizada, y el seguimiento tiene que seguir (sobre todo con el mouse).
async function loopTrack(track) {
  const reader = new MediaStreamTrackProcessor({ track, maxBufferSize: 1 }).readable.getReader();
  while (!stopped) {
    const { value: f, done } = await reader.read();
    if (done) { if (!stopped) throw new Error('la cámara terminó'); return; }
    try { process(performance.now(), f, f.displayWidth, f.displayHeight); } finally { f.close(); }
  }
}
function loopVfc() { if (!stopped) video.requestVideoFrameCallback((now) => { process(now); loopVfc(); }); }
function loopRaf() { if (!stopped) requestAnimationFrame((now) => { if (video.currentTime !== lastVideoTime) { lastVideoTime = video.currentTime; process(now); } loopRaf(); }); }

function process(now, source = video, w = video.videoWidth, h = video.videoHeight) {
  if (stopped) return;
  frame++; fpsCount++;
  if (now - fpsT >= 1000) { fps = Math.round(fpsCount * 1000 / (now - fpsT)); fpsCount = 0; fpsT = now; }
  let hands = [], main = null, body = { lm: null, head: null };
  if (cfg.hands) ({ hands, main } = trackHands(source, now, w, h)); else releaseHands();
  if (cfg.head) body = trackHead(source, now, w, h);
  if (!document.hidden) draw(hands, main, body, w, h);
}

function draw(hands, main, body, w, h) {
  if (canvas.width !== w) { canvas.width = w; canvas.height = h; }
  video.style.transform = cfg.mirror ? 'scaleX(-1)' : '';  // las coordenadas ya vienen corregidas: el vídeo se refleja igual
  ctx.clearRect(0, 0, w, h);
  if (body.lm) {
    const P = (i) => [(cfg.mirror ? 1 - body.lm[i].x : body.lm[i].x) * w, body.lm[i].y * h];
    ctx.lineWidth = 2; ctx.strokeStyle = body.head ? 'rgba(120,180,255,0.8)' : 'rgba(255,255,255,0.35)';
    ctx.beginPath();
    for (const [a, b] of BODY_LINKS) { const [ax, ay] = P(a), [bx, by] = P(b); ctx.moveTo(ax, ay); ctx.lineTo(bx, by); }
    ctx.stroke();
    if (body.head) {
      let cx = 0, cy = 0;
      for (const i of HEAD_POINTS) { const [x, y] = P(i); cx += x; cy += y; }
      cx /= HEAD_POINTS.length; cy /= HEAD_POINTS.length;
      ctx.strokeStyle = '#78b4ff'; ctx.lineWidth = 3;
      ctx.beginPath(); ctx.arc(cx, cy, 10, 0, 7); ctx.moveTo(cx - 18, cy); ctx.lineTo(cx + 18, cy); ctx.moveTo(cx, cy - 18); ctx.lineTo(cx, cy + 18); ctx.stroke();
    }
  }
  if (cfg.hands && cfg.mouse && !calibrating && handMouse.zone) {
    // La zona equivale a la pantalla; el punto es donde está el cursor
    const zw = cfg.zoneSize * w, zh = cfg.zoneSize * h, zx = handMouse.zone[0] * w, zy = handMouse.zone[1] * h;
    ctx.strokeStyle = '#ffcc33'; ctx.lineWidth = 3; ctx.setLineDash([12, 8]); ctx.strokeRect(zx, zy, zw, zh); ctx.setLineDash([]);
    if (mouseOut) { ctx.fillStyle = mouseOut.down ? '#3ce6a0' : '#ffcc33'; ctx.beginPath(); ctx.arc(zx + mouseOut.x * zw, zy + mouseOut.y * zh, mouseOut.down ? 14 : 9, 0, 7); ctx.fill(); }
  }
  for (const hand of hands) {
    const P = (i) => [hand.landmarks[i][0] * w, hand.landmarks[i][1] * h];
    ctx.lineWidth = 3; ctx.strokeStyle = hand.pinch ? '#3ce6a0' : 'rgba(255,255,255,0.75)';
    ctx.beginPath();
    for (const [a, b] of HAND_LINKS) { const [ax, ay] = P(a), [bx, by] = P(b); ctx.moveTo(ax, ay); ctx.lineTo(bx, by); }
    ctx.stroke();
    for (let i = 0; i < 21; i++) { const [x, y] = P(i); ctx.fillStyle = i === 4 || i === 8 ? '#ffcc33' : '#ffffff'; ctx.beginPath(); ctx.arc(x, y, i === 4 || i === 8 ? 6 : 4, 0, 7); ctx.fill(); }
    const tx = hand.indexTip.x * w, ty = hand.indexTip.y * h;
    ctx.strokeStyle = hand.pinch ? '#3ce6a0' : '#ff5a5a'; ctx.lineWidth = 3;
    ctx.beginPath(); ctx.arc(tx, ty, hand.pinch ? 18 : 12, 0, 7); ctx.stroke();
    ctx.fillStyle = '#fff'; ctx.font = '600 22px system-ui';
    ctx.fillText(`${hand.handedness === 'Right' ? 'Derecha' : 'Izquierda'}${hand.pinch ? ' · PINZA' : ''}`, P(0)[0] - 40, P(0)[1] + 34);
  }
  $('fps').textContent = fps;
  $('ws').textContent = wsOk ? 'conectado (UDP 47721 · ws /ws)' : 'sin servidor';
  $('ws').className = wsOk ? 'ok' : 'bad';
  $('tip').textContent = !cfg.hands ? 'desactivado' : main ? `x ${main.indexTip.x.toFixed(3)}  y ${main.indexTip.y.toFixed(3)}` : '—';
  $('pinch').textContent = !cfg.hands ? '—' : main ? (main.pinch ? 'SÍ' : 'no') + `  (${main.pinchRatio.toFixed(2)})` : '—';
  $('pinch').className = main && main.pinch ? 'ok' : '';
  $('mouse').textContent = !(cfg.hands && cfg.mouse) ? 'desactivado' : helper === 'missing' ? 'falta compilar crvr_hand_mouse' : helper === 'blocked' ? 'ventana de administrador: no se puede' : !mouseOut ? 'no veo tu mano' : mouseOut.down ? 'CLIC' : handMouse.touching ? 'SCROLL' : handMouse.scrolling ? 'dedos separados: quieto' : handMouse.rightDone ? 'CLIC DERECHO' : 'moviendo';
  $('mouse').className = cfg.mouse && (helper === 'missing' || helper === 'blocked') ? 'bad' : mouseOut?.down ? 'ok' : '';
  const cm = (v) => `${v >= 0 ? '+' : '−'}${Math.abs(v * 100).toFixed(1)}`;
  const hd = body.head;
  $('head').textContent = !cfg.head ? 'desactivado' : hd ? `x ${cm(hd.rel.x)}  y ${cm(hd.rel.y)}  z ${cm(hd.rel.z)} cm` : headLost > 15 ? 'no te veo' : '…';
  $('head').className = cfg.head && !hd && headLost > 15 ? 'bad' : '';
  $('dist').textContent = hd ? `${hd.dist.toFixed(2)} m` : '—';
  const dot = $('cursor');
  if (main) { dot.style.display = 'block'; dot.style.left = `${main.indexTip.x * 100}%`; dot.style.top = `${main.indexTip.y * 100}%`; dot.classList.toggle('on', main.pinch); }
  else dot.style.display = 'none';
}

function setStatus(t) { $('status').textContent = t; $('status').style.display = t ? 'block' : 'none'; }

// --- Controles ---
const bindCheck = (id, key, after) => {
  $(id).checked = cfg[key];
  $(id).onchange = (e) => { cfg[key] = e.target.checked; save(); after?.(); };
};
const bindRange = (id, key, fmt, after) => {
  const show = () => { $(id).value = cfg[key]; $(id + 'Val').textContent = fmt(cfg[key]); };
  show();
  $(id).oninput = (e) => { cfg[key] = +e.target.value; $(id + 'Val').textContent = fmt(cfg[key]); save(); after?.(); };
  return show;
};
bindCheck('useHands', 'hands', () => sendMouseMode());
$('useMouse').checked = cfg.mouse;
$('useMouse').onchange = (e) => setMouse(e.target.checked);
bindRange('scroll', 'scrollSpeed', (v) => `× ${v.toFixed(1)}`);
bindRange('zone', 'zoneSize', (v) => `${Math.round(v * 100)} %`);
bindCheck('useHead', 'head', setZero);
bindCheck('mirror', 'mirror', setZero);
bindCheck('scrollInvert', 'scrollInvert');
bindCheck('smooth', 'smoothing');
const showPinch = bindRange('sens', 'pinchOn', (v) => v.toFixed(2), () => { cfg.pinchOff = +(cfg.pinchOn * 1.5).toFixed(2); save(); });
// Cambiar la escala cambia la posición absoluta: se vuelve a tomar el cero (también en el visor).
bindRange('gain', 'headGain', (v) => `× ${v.toFixed(1)}`, setZero);
bindRange('depth', 'depthGain', (v) => (v === 0 ? 'no' : `× ${v.toFixed(1)}`), setZero);
bindRange('hfov', 'hfov', (v) => `${v}°`, setZero);
$('zero').onclick = setZero;

// --- Asistente de calibración ---
setupCalibration({
  isCalibrated: () => !!cfg.calibrated,
  // Mientras tanto la mano no mueve el mouse, y hacen falta las manos aunque estuvieran desactivadas
  begin() { calibrating = true; cfg.hands = true; $('useHands').checked = true; sendMouseMode(); },
  end() { calibrating = false; sendMouseMode(); },
  apply(limits, useMouse) { Object.assign(cfg, limits, { calibrated: Date.now() }); save(); showPinch(); if (useMouse) setMouse(true); },
  clear() { Object.assign(cfg, GESTURE_DEFAULTS); delete cfg.calibrated; save(); showPinch(); },
});

init().catch((e) => {
  console.error(e);
  setStatus(e.name === 'NotAllowedError' ? 'El navegador no tiene permiso para la cámara: permítelo en el icono de la barra de direcciones y recarga.'
    : e.name === 'NotFoundError' ? 'No se encontró ninguna cámara.' : e.name === 'NotReadableError' ? 'La cámara está en uso por otra app (Zoom, Discord, OBS…).'
    : 'Error: ' + e.message);
});
