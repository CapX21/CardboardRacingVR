// Asistente de calibración: guía los gestos, guarda unos segundos de cada uno y aplica los límites de calibration.js.
// Avanza con los fotogramas (evento crvr-hands): si no se ve la mano, espera.
import { calibrate, checkStep, verify } from '/calibration.js';

// Dibujo esquemático: extremo de cada dedo [pulgar, índice, medio, anular, meñique]
const TIPS = {
  open: [[8, 44], [28, 10], [42, 5], [56, 10], [70, 22]],
  pinch: [[11, 33], [15, 30], [42, 42], [54, 44], [65, 48]],
  fist: [[40, 62], [31, 46], [42, 44], [54, 45], [65, 49]],
  together: [[36, 62], [37, 8], [43, 6], [54, 46], [65, 50]],
  apart: [[36, 62], [20, 12], [52, 8], [54, 46], [65, 50]],
  right: [[62, 38], [26, 10], [40, 5], [54, 10], [64, 36]],
};
const BASES = [[24, 70], [31, 56], [42, 54], [54, 55], [65, 59]];
const drawing = (id) => `<svg viewBox="0 0 84 96" aria-hidden="true"><rect x="25" y="54" width="46" height="38" rx="13" fill="#e8eaf0"/>${BASES.map((b, i) => `<line x1="${b[0]}" y1="${b[1]}" x2="${TIPS[id][i][0]}" y2="${TIPS[id][i][1]}" stroke="${(id === 'pinch' && i < 2) || (id === 'right' && (i === 0 || i === 4)) || (/together|apart/.test(id) && (i === 1 || i === 2)) ? '#ffcc33' : '#e8eaf0'}" stroke-width="9" stroke-linecap="round"/>`).join('')}</svg>`;

const STEPS = [
  { id: 'open', ms: 2500, title: 'Mano abierta', text: 'De frente a la cámara, con los dedos estirados. Muévela un poco.' },
  { id: 'pinch', ms: 7000, title: 'Clic: 5 pinzas', text: 'Junta pulgar e índice y sepáralos, como te sea cómodo.' },
  { id: 'fist', ms: 2500, title: 'Puño cerrado', text: 'Así aprendo a no confundirlo con un clic.' },
  { id: 'together', ms: 3000, title: 'Índice y medio juntos', text: 'Los otros dedos doblados. Con este gesto harás scroll.' },
  { id: 'apart', ms: 3000, title: 'Índice y medio separados', text: 'Igual que antes, pero en V. Así no se mueve la página.' },
  { id: 'right', ms: 7000, title: 'Clic derecho: 5 toques', text: 'Junta pulgar y meñique y sepáralos, con los otros dedos estirados.' },
];
const READY_MS = 2500, NOTE_MS = 900, FAIL_MS = 3500, TRIES = 3;

export function setupCalibration(host) {
  const $ = (id) => document.getElementById(id), box = $('calib');
  let run = null;   // { i, phase, left, tries, rec, samples, last, limits }

  const info = () => {
    const done = host.isCalibrated();
    $('calibInfo').textContent = done ? 'Los gestos están ajustados a tu mano. Repítelo si cambias de cámara o de sitio.' : 'Ajusta los gestos a tu mano y a tu cámara. Es cosa de un minuto.';
    $('calibStart').textContent = done ? 'Calibrar otra vez' : 'Calibrar';
    $('calibStart').className = done ? '' : 'main';
    $('calibClear').style.display = done ? '' : 'none';
  };
  const show = (html, full) => { box.className = full ? 'open full' : 'open'; box.innerHTML = `<div class="panel">${html}</div>`; };
  const on = (id, f) => { const b = $(id); if (b) b.onclick = f; };

  function start() {
    host.begin();
    run = { i: 0, tries: 0, rec: {}, samples: [], last: 0 };
    phase('ready', READY_MS);
  }
  function close() { run = null; box.className = ''; box.innerHTML = ''; host.end(); info(); }
  function phase(name, ms, note = '') {
    Object.assign(run, { phase: name, left: ms, total: ms, note });
    const s = STEPS[run.i];
    show(`${drawing(s.id)}<h3>${s.title}</h3><p id="calibText"></p><div class="bar"><i id="calibBar"></i></div>
      <span></span><div class="row"><button id="calibCancel">Cancelar</button></div>`);
    on('calibCancel', close);
    paint(true);
  }
  function paint(seen) {
    const s = STEPS[run.i], t = $('calibText'); if (!t) return;
    const warn = run.phase === 'fail' || !seen;
    t.className = warn ? 'warn' : '';
    t.textContent = run.phase === 'fail' ? run.note : !seen && run.phase !== 'ok' ? 'No veo tu mano: ponla frente a la cámara.'
      : run.phase === 'ok' ? 'Listo.' : run.phase === 'ready' ? `${s.text} Empieza en ${Math.ceil(run.left / 1000)}…` : s.text;
    $('calibBar').style.width = run.phase === 'rec' ? `${100 * (1 - run.left / run.total)}%` : run.phase === 'ok' ? '100%' : '0';
    box.dataset.phase = run.phase; box.dataset.step = s.id;
  }
  function next() {
    run.tries = 0;
    if (++run.i < STEPS.length) phase('ready', READY_MS); else finish();
  }
  function onFrame(m) {
    if (!run || run.phase === 'done') return;
    const seen = m.hands.length > 0, dt = run.last ? Math.min(150, m.t - run.last) : 0;
    run.last = m.t;
    if (seen || run.phase === 'ok' || run.phase === 'fail') run.left -= dt;
    if (run.phase === 'rec') run.samples.push({ t: m.t, hands: m.hands, aspect: m.height / m.width });
    if (run.left > 0) { paint(seen); return; }
    const id = STEPS[run.i].id;
    if (run.phase === 'ready') { run.samples = []; phase('rec', STEPS[run.i].ms); }
    else if (run.phase === 'rec') {
      const problem = checkStep(id, run.samples, run.rec);
      if (!problem) { run.rec[id] = run.samples; phase('ok', NOTE_MS); }
      else if (++run.tries < TRIES) phase('fail', FAIL_MS, `${problem} Lo repetimos.`);
      else { run.skip = true; phase('fail', FAIL_MS, `${problem} Lo dejo con los valores normales y seguimos.`); }
    } else if (run.phase === 'fail' && !run.skip) phase('ready', READY_MS);
    else { run.skip = false; next(); }
  }
  function finish() {
    run.phase = 'done'; box.dataset.phase = 'done';
    const limits = calibrate(run.rec), r = verify(run.rec, limits);
    const line = (name, x, text) => `<li>${x.state === 'good' ? '✅' : x.state === 'skipped' ? '➖' : '⚠️'} <b>${name}:</b> ${x.state === 'skipped' ? 'sin calibrar, con los valores normales' : text}</li>`;
    const weak = [r.left, r.right, r.scroll].some((x) => x.state !== 'good') || r.loose > 0;
    show(`${drawing('open')}<h3>${weak ? 'Calibrado, con algún aviso' : 'Calibrado'}</h3><p>Esto es lo que habría reconocido de lo que acabas de hacer:</p>
      <ul>${line('Clic', r.left, `${r.left.done} de ${r.left.total}`)}${line('Clic derecho', r.right, `${r.right.done} de ${r.right.total}`)}${line('Scroll', r.scroll, r.scroll.state === 'good' ? 'distingue bien juntos y separados' : 'a veces confunde juntos y separados')}
      ${r.loose ? `<li>⚠️ <b>Clics de más:</b> ${r.loose}</li>` : ''}</ul>
      <span></span><div class="row"><button class="main" id="calibUse">Guardar y usar la mano</button><button id="calibSave">Solo guardar</button><button id="calibAgain">Repetir</button><button id="calibCancel">Descartar</button></div>`, true);
    on('calibUse', () => { host.apply(limits, true); close(); });
    on('calibSave', () => { host.apply(limits, false); close(); });
    on('calibAgain', start);
    on('calibCancel', close);
  }

  $('calibStart').onclick = () => { if (!run) start(); };
  $('calibClear').onclick = () => { host.clear(); info(); };
  addEventListener('keydown', (e) => { if (e.key === 'Escape' && run) close(); });
  addEventListener('crvr-hands', (e) => onFrame(e.detail));
  info();
}
