// Cardboard Racing VR: «Ver en el visor».
// Pone un botón sobre los vídeos de cualquier web y, al pulsarlo, abre una sesión WebXR (immersive-vr) que dibuja el
// vídeo en el visor de SteamVR: esfera 360°, 360° 3D arriba/abajo, 180° 3D lado a lado, 180° o pantalla de cine.
// YouTube en el PC no ofrece ver en visor: esto lo suple leyendo los fotogramas del <video> de la página.
// Teclas durante la sesión: Esc sale, R recoloca el frente, la barra espaciadora y el resto siguen siendo de la web.
(() => {
  if (window.__crvrXr) return;
  window.__crvrXr = true;

  const MODES = [
    ['auto', 'Auto'],
    ['flat', 'Pantalla de cine'],
    ['eac', '360° YouTube (cubo EAC)'],
    ['360', '360° (equirrectangular)'],
    ['360tb', '360° 3D (arriba/abajo)'],
    ['180sbs', '180° 3D (lado a lado)'],
    ['180', '180°'],
  ];
  const MODE_ID = { flat: 0, '360': 1, '360tb': 2, '180sbs': 3, '180': 4, eac: 5 };
  const status = (window.__crvrStatus = { state: 'idle' });
  let mode = 'auto';
  try { mode = localStorage.getItem('crvr.mode') || 'auto'; } catch (e) {}

  // ------------------------------------------------------------------------------------------- botón sobre el vídeo
  const host = document.createElement('div');
  host.style.cssText = 'position:fixed;z-index:2147483647;display:none;top:0;left:0';
  const root = host.attachShadow({ mode: 'closed' });
  // Sin innerHTML: YouTube y otras webs exigen Trusted Types.
  const el = (tag, cls, text) => {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text) e.textContent = text;
    return e;
  };
  const style = el('style', '', `
    .bar { display:flex; gap:6px; align-items:center; font:600 13px system-ui, sans-serif; }
    button, select { font:inherit; border:0; border-radius:8px; padding:7px 11px; cursor:pointer;
      background:rgba(14,16,19,.88); color:#fff; box-shadow:0 2px 8px rgba(0,0,0,.4); }
    button:hover { background:#2fe3a3; color:#0e1013; }
    select { padding:7px 6px; }
    .msg { margin-top:6px; max-width:340px; padding:7px 10px; border-radius:8px; background:rgba(14,16,19,.92);
      color:#ffd479; font:500 12px system-ui, sans-serif; display:none; }`);
  const bar = el('div', 'bar');
  const btn = el('button', '', 'Ver en el visor');
  const sel = el('select');
  const msgEl = el('div', 'msg');
  bar.append(btn, sel);
  root.append(style, bar, msgEl);
  for (const [v, label] of MODES) sel.add(new Option(label, v, false, v === mode));
  sel.addEventListener('change', () => {
    mode = sel.value;
    try { localStorage.setItem('crvr.mode', mode); } catch (e) {}
  });
  document.documentElement.appendChild(host);

  let target = null;
  let hideTimer = 0;
  function message(text) {
    msgEl.textContent = text;
    msgEl.style.display = text ? 'block' : 'none';
    status.message = text;
  }
  // Rectángulo útil de un vídeo: en YouTube 360 el <video> queda oculto tras su lienzo WebGL; vale el del reproductor.
  function rectOf(v) {
    const r = v.getBoundingClientRect();
    if (r.width >= 240 && r.height >= 135) return r;
    const p = v.closest('.html5-video-player');
    return p ? p.getBoundingClientRect() : r;
  }
  function videoAt(x, y) {
    let best = null, area = 0;
    for (const v of document.querySelectorAll('video')) {
      const r = rectOf(v);
      if (r.width < 240 || r.height < 135) continue;
      if (x < r.left || x > r.right || y < r.top || y > r.bottom) continue;
      if (r.width * r.height > area) { best = v; area = r.width * r.height; }
    }
    return best;
  }
  function place(v) {
    const parent = document.fullscreenElement || document.documentElement;
    if (host.parentNode !== parent) parent.appendChild(host);
    const r = rectOf(v);
    host.style.left = Math.max(4, r.left + 12) + 'px';
    host.style.top = Math.max(4, r.top + 12) + 'px';
    host.style.display = 'block';
  }
  document.addEventListener('mousemove', (e) => {
    const v = videoAt(e.clientX, e.clientY);
    if (v) {
      target = v;
      place(v);
      clearTimeout(hideTimer);
      hideTimer = setTimeout(() => { if (!host.matches(':hover') && !session) host.style.display = 'none'; }, 2500);
    }
  }, { passive: true, capture: true });
  btn.addEventListener('click', (e) => {
    e.stopPropagation();
    if (session) session.end();
    else if (target) enter(target);
  });

  // ------------------------------------------------------------------------------------------------ sesión WebXR
  let session = null;

  function autoMode(v) {
    const ar = v.videoWidth / Math.max(1, v.videoHeight);
    const yt = v.closest('.html5-video-player');
    // YouTube 360: el reproductor pinta el vídeo con su propio lienzo WebGL.
    const spherical = yt && (yt.classList.contains('ytp-webgl-spherical') || yt.classList.contains('ytp-spherical'));
    // YouTube en el PC sirve el 360 como cubo EAC 3×2 (p. ej. 852×480, 3840×2160); algunos vídeos, equirrectangular 2:1.
    if (spherical) return Math.abs(ar - 2) < 0.05 ? '360' : 'eac';
    return 'flat';
  }

  const VS = `#version 300 es
in vec2 aPos; out vec2 vNdc;
void main() { vNdc = aPos; gl_Position = vec4(aPos, 0.0, 1.0); }`;
  const FS = `#version 300 es
precision highp float;
in vec2 vNdc; out vec4 o;
uniform mat4 uInvVP;      // clip -> espacio del vídeo (solo rotación; el frente se fija al entrar o con R)
uniform sampler2D uTex;
uniform int uMode;        // 0 cine, 1 360, 2 360 arriba/abajo, 3 180 lado a lado, 4 180, 5 cubo EAC (YouTube)
uniform vec2 uPad;        // EAC: 2 píxeles de margen por cara, en coordenadas de textura
uniform int uEye;         // 0 izquierdo, 1 derecho
uniform vec3 uScreen;     // cine: ancho, alto, distancia (m)
uniform vec3 uEyePos;     // cine: ojo en el espacio del vídeo (m)
const float PI = 3.14159265;
vec2 eyeRect(vec2 uv) {
  if (uMode == 2) return vec2(uv.x, uv.y * 0.5 + (uEye == 1 ? 0.5 : 0.0));
  if (uMode == 3) return vec2(uv.x * 0.5 + (uEye == 1 ? 0.5 : 0.0), uv.y);
  return uv;
}
// Cubo equiangular 3×2 de YouTube, mismo esquema que el filtro v360 de FFmpeg (entrada "eac"):
// fila de arriba izquierda, frente, derecha; fila de abajo abajo, detrás, arriba, giradas 270°, 90° y 270°.
vec2 eacUv(vec3 dir) {
  vec3 v = vec3(dir.x, -dir.y, -dir.z);   // FFmpeg: x derecha, y abajo, z delante
  vec3 a = abs(v);
  float uf, vf;
  int face;                                // posición en "lfrdbu"
  if (a.x >= a.y && a.x >= a.z) {
    if (v.x > 0.0) { face = 2; uf = -v.z / v.x; vf = v.y / v.x; }
    else           { face = 0; uf = -v.z / v.x; vf = -v.y / v.x; }
  } else if (a.y > a.x && a.y >= a.z) {
    if (v.y > 0.0) { face = 3; uf = v.x / v.y; vf = -v.z / v.y; }
    else           { face = 5; uf = -v.x / v.y; vf = -v.z / v.y; }
  } else {
    if (v.z > 0.0) { face = 1; uf = v.x / v.z; vf = v.y / v.z; }
    else           { face = 4; uf = v.x / v.z; vf = -v.y / v.z; }
  }
  float t;
  if (face == 4) { t = uf; uf = -vf; vf = t; }                       // 90°
  else if (face == 3 || face == 5) { t = -uf; uf = vf; vf = t; }      // 270°
  uf = (2.0 / PI) * atan(uf) + 0.5;
  vf = (2.0 / PI) * atan(vf) + 0.5;
  float col = float(face % 3), row = float(face / 3);
  return vec2((uf + col) * (1.0 - 2.0 * uPad.x) / 3.0 + uPad.x, vf * (0.5 - 2.0 * uPad.y) + uPad.y + 0.5 * row);
}

void main() {
  vec4 p = uInvVP * vec4(vNdc, 0.0, 1.0);
  vec3 d = normalize(p.xyz / p.w);
  vec3 col = vec3(0.015, 0.017, 0.02);
  if (uMode == 0) {
    if (d.z < -1e-4) {
      float t = (-uScreen.z - uEyePos.z) / d.z;
      vec3 h = uEyePos + t * d;
      vec2 uv = vec2(h.x / uScreen.x + 0.5, 0.5 - h.y / uScreen.y);
      if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) col = texture(uTex, uv).rgb;
    }
  } else if (uMode == 5) {
    col = texture(uTex, eacUv(d)).rgb;
  } else {
    float lon = atan(d.x, -d.z);
    float lat = acos(clamp(d.y, -1.0, 1.0));
    vec2 uv;
    if (uMode >= 3) {
      if (abs(lon) > PI * 0.5) { o = vec4(col, 1.0); return; }
      uv = vec2(lon / PI + 0.5, lat / PI);
    } else {
      uv = vec2(lon / (2.0 * PI) + 0.5, lat / PI);
    }
    col = texture(uTex, eyeRect(uv)).rgb;
  }
  o = vec4(col, 1.0);
}`;

  // Matrices 4×4 en columnas (como WebXR).
  function mul(a, b) {
    const r = new Float32Array(16);
    for (let c = 0; c < 4; c++) for (let rr = 0; rr < 4; rr++) {
      let s = 0;
      for (let k = 0; k < 4; k++) s += a[k * 4 + rr] * b[c * 4 + k];
      r[c * 4 + rr] = s;
    }
    return r;
  }
  function invert(m) {
    const inv = new Float32Array(16);
    inv[0] = m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
    const det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    for (let i = 0; i < 16; i++) inv[i] /= det || 1;
    return inv;
  }
  function rotY(a) {  // rotación en torno a y (columnas)
    const c = Math.cos(a), s = Math.sin(a);
    return new Float32Array([c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1]);
  }
  function yawOf(q) {  // yaw de la dirección de la vista (−z) de un cuaternión
    const x = q.x, y = q.y, z = q.z, w = q.w;
    const fx = -2 * (x * z + w * y), fz = -(1 - 2 * (x * x + y * y));
    return Math.atan2(-fx, -fz);
  }

  window.__crvrShaders = { VS, FS };  // para pruebas (en la extensión vive en su mundo aislado)

  async function enter(video) {
    message('');
    if (!navigator.xr) return message('Este navegador no tiene WebXR.');
    let s;
    try {
      s = await navigator.xr.requestSession('immersive-vr', { optionalFeatures: ['local'] });
    } catch (e) {
      status.state = 'error';
      status.error = e.name + ': ' + e.message;
      return message('No se pudo entrar en VR (' + e.name + '). ¿Están abiertos SteamVR y Cardboard Racing VR? ' +
        'Si Chrome preguntó por los dispositivos de realidad virtual, permítelo.');
    }
    session = s;
    status.state = 'starting';
    const chosen = mode === 'auto' ? autoMode(video) : mode;
    status.mode = chosen;
    btn.textContent = 'Salir del visor (Esc)';

    const canvas = document.createElement('canvas');
    const gl = canvas.getContext('webgl2', { xrCompatible: true, alpha: false, antialias: false, depth: false });
    const prog = gl.createProgram();
    for (const [type, src] of [[gl.VERTEX_SHADER, VS], [gl.FRAGMENT_SHADER, FS]]) {
      const sh = gl.createShader(type);
      gl.shaderSource(sh, src);
      gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) console.error('[CRVR] shader', gl.getShaderInfoLog(sh));
      gl.attachShader(prog, sh);
    }
    gl.linkProgram(prog);
    const loc = (n) => gl.getUniformLocation(prog, n);
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([20, 20, 24, 255]));

    s.updateRenderState({ baseLayer: new XRWebGLLayer(s, gl) });
    let ref;
    try { ref = await s.requestReferenceSpace('local'); }
    catch (e) { ref = await s.requestReferenceSpace('viewer'); status.refSpace = 'viewer'; }
    let front = null;        // yaw del frente (rad)
    let origin = null;       // posición de la cabeza al fijar el frente
    let lastTime = -1, frames = 0, uploads = 0, t0 = performance.now();
    let recenter = true;

    const onKey = (e) => {
      if (e.key === 'Escape') { e.preventDefault(); s.end(); }
      else if (e.key === 'r' || e.key === 'R') recenter = true;
    };
    document.addEventListener('keydown', onKey, true);
    s.addEventListener('end', () => {
      document.removeEventListener('keydown', onKey, true);
      session = null;
      status.state = 'idle';
      btn.textContent = 'Ver en el visor';
    });

    // Solo se sube un fotograma cuando el vídeo tiene uno nuevo (subir 4K en cada frame del visor ahoga Chrome).
    let newFrame = true;
    if (video.requestVideoFrameCallback) {
      const onVf = () => { newFrame = true; if (session === s) video.requestVideoFrameCallback(onVf); };
      video.requestVideoFrameCallback(onVf);
    }
    let lastErr = '';
    function onFrame(time, frame) {
      s.requestAnimationFrame(onFrame);
      try { drawFrame(frame); } catch (e) {
        // Un error no debe parar el bucle: si no se entregan fotogramas, SteamVR dice que la página no responde.
        const m = e.name + ': ' + e.message;
        status.error = m;
        if (m !== lastErr) { lastErr = m; console.error('[CRVR]', e); message('Error al dibujar: ' + m); }
      }
    }
    function drawFrame(frame) {
      const layer = s.renderState.baseLayer;
      gl.bindFramebuffer(gl.FRAMEBUFFER, layer.framebuffer);
      const pose = frame.getViewerPose(ref);
      if (!pose) { gl.clearColor(0.08, 0.08, 0.1, 1); gl.clear(gl.COLOR_BUFFER_BIT); return; }
      if (recenter) {
        front = yawOf(pose.transform.orientation);
        const p = pose.transform.position;
        origin = [p.x, p.y, p.z];
        recenter = false;
      }
      // Fotograma nuevo del vídeo → textura. Si la web no permite leerlo (sin CORS), se avisa.
      if (video.readyState >= 2 && (video.requestVideoFrameCallback ? newFrame : video.currentTime !== lastTime)) {
        newFrame = false;
        lastTime = video.currentTime;
        try {
          gl.bindTexture(gl.TEXTURE_2D, tex);
          gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, video);
          uploads++;
        } catch (e) {
          status.state = 'tainted';
          message('Esta web no deja leer los fotogramas de su vídeo (protección o sin CORS): no se puede mostrar en el visor.');
          s.end();
          return;
        }
      }
      gl.useProgram(prog);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf);
      const aPos = gl.getAttribLocation(prog, 'aPos');
      gl.enableVertexAttribArray(aPos);
      gl.vertexAttribPointer(aPos, 2, gl.FLOAT, false, 0, 0);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, tex);
      gl.uniform1i(loc('uTex'), 0);
      gl.uniform1i(loc('uMode'), MODE_ID[chosen]);
      const vw = video.videoWidth || 16, vh = video.videoHeight || 9;
      const width = 4.0;                                   // pantalla de cine: 4 m a 3 m (~67°)
      gl.uniform3f(loc('uScreen'), width, width * vh / vw, 3.0);
      gl.uniform2f(loc('uPad'), 2 / vw, 2 / vh);
      // status.debugYaw (grados): solo para pruebas sin visor puesto, gira el frente.
      const toVideo = rotY(front + (status.debugYaw || 0) * Math.PI / 180);  // espacio del vídeo -> mundo
      const fromWorld = invert(toVideo);
      for (const view of pose.views) {
        const vp = layer.getViewport(view);
        gl.viewport(vp.x, vp.y, vp.width, vp.height);
        const v = view.transform.inverse.matrix.slice();   // mundo -> vista, sin traslación
        v[12] = 0; v[13] = 0; v[14] = 0;
        const invVP = mul(fromWorld, invert(mul(view.projectionMatrix, v)));
        gl.uniformMatrix4fv(loc('uInvVP'), false, invVP);
        gl.uniform1i(loc('uEye'), view.eye === 'right' ? 1 : 0);
        const p = view.transform.position;
        const rel = [p.x - origin[0], p.y - origin[1], p.z - origin[2], 0];
        const e = mul(fromWorld, new Float32Array([rel[0], rel[1], rel[2], 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]));
        gl.uniform3f(loc('uEyePos'), e[0], e[1], e[2]);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
      }
      frames++;
      status.state = 'running';
      status.frames = frames;
      status.uploads = uploads;
      status.fps = Math.round(frames * 1000 / (performance.now() - t0));
      status.video = vw + 'x' + vh;
    }
    s.requestAnimationFrame(onFrame);
  }
})();
