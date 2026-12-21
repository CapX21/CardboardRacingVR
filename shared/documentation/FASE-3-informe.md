# Informe de la Fase 3 — Streaming de vídeo

Fecha: 2026-11-30 · Estado: **funcional por USB y medido en el Galaxy S24** (hito H2). Vídeo por Wi-Fi/UDP no
implementado (aplazado junto con el modo Wi-Fi, por decisión de usar cable).

## 1. Qué funciona

* El PC genera en la GPU NVIDIA un **patrón de prueba estéreo side-by-side**:
  * rejilla cada 10°/30°, horizonte y marcas de dirección (delante verde, derecha roja, izquierda azul);
  * número de frame, cuadrado magenta en el ojo izquierdo y cian en el derecho;
  * una barra que avanza en cada frame.
  La rejilla gira con la pose del teléfono.
* Lo codifica con **NVENC** (HEVC o H.264, tuning de latencia ultrabaja, sin B-frames, GOP infinito, CBR con VBV de
  1 frame, IDR bajo demanda, preset P1 por defecto) y lo envía por **TCP sobre `adb reverse`** (puerto 47702).
* El S24 lo decodifica con **`c2.qti.hevc.decoder.low_latency`** (o `c2.qti.avc.decoder.low_latency`) con
  `KEY_LOW_LATENCY`, `KEY_PRIORITY=0` y `vendor.qti-ext-dec-low-latency.enable`, y lo muestra a pantalla completa
  centrado (sin distorsión de lentes: eso es la Fase 4).
* Pérdidas: el teléfono detecta huecos en la numeración, descarta hasta el siguiente IDR y lo pide
  (`REQUEST_KEYFRAME`); el PC lo genera en el siguiente frame.
* App de escritorio: tarjeta "Vídeo de prueba" (resolución, fps, códec, bitrate en vivo, preset, estadísticas del PC y
  del teléfono). App del teléfono: el vídeo pasa a primer plano al empezar el stream; tocar la imagen vuelve a la UI.

## 2. Mediciones (USB, ahorro de energía desactivado, pantalla a 120 Hz)

Latencias en ms, media / p95. "Inicio" = comienzo del frame en el PC, convertido al reloj del teléfono con la
sincronización PING/PONG (error de la sincronización ≈ ±1 ms, RTT 1,1–1,9 ms).

| Modo | Códec / Mbps | GPU+NVENC (PC) | Inicio→recibido | Decodificación | Inicio→entregado | Pose→entregado | Frames | Descartados |
|---|---|---|---|---|---|---|---|---|
| 1920×1080 @ 60 | HEVC 30 | 5,9 / 10,2 | 6,7 / 11,1 | 4,1 / 5,8 | 11,2 / 15,3 | 22,1 / 26,1 | 60 fps | 0 |
| 1920×1080 @ 90 | HEVC 30 | 5,5 / 9,7 | 6,6 / 10,7 | 3,6 / 4,7 | 10,6 / 14,9 | 21,4 / 25,4 | 90 fps | 0 |
| 2560×1440 @ 72 | HEVC 40 | 8,8 / 13,5 | 10,1 / 14,3 | 4,3 / 5,1 | 14,9 / 19,2 | 25,7 / 30,2 | 72 fps | 0 |
| 2560×1440 @ 90 | HEVC 50 | 6,5 / 10,2 | 7,8 / 11,5 | 4,3 / 5,6 | 12,5 / 16,3 | 23,5 / 27,8 | 90 fps | 0 |
| 3840×2160 @ 60 | HEVC 60 | 13,3 / 17,7 | 15,8 / 20,7 | 5,7 / 6,5 | 22,0 / 26,9 | 33,1 / 37,3 | 60 fps | 0 |
| 2560×1440 @ 72 | H.264 40 | 8,5 / 13,6 | 10,2 / 14,8 | 4,8 / 5,7 | 15,4 / 19,9 | 26,4 / 31,2 | 72 fps | 0 |

* **Estabilidad 30 min** (2560×1440 @ 72, HEVC 40 Mbps): 129.627 frames codificados, 129.589 enviados (los 38
  restantes, antes de que el teléfono abriera el canal), **0 fallos de envío, 0 descartes**, sin frames tarde en el
  PC. Estado térmico del teléfono: normal.
* **Pérdidas simuladas** (1 frame P de cada 300 sin enviar): siempre detectadas; recuperación con IDR en **13–20 ms**
  (1–2 frames a 72 fps).
* El transporte USB apenas cuenta: el envío en el PC tarda 0,03 ms y el tramo recibido−(GPU+NVENC) es ≈ 1 ms.
* Datos: `tests/measurements/2026-11-30-video-matriz*.{md,txt}`, `…-video-estabilidad-30min*`.

**Contra los criterios de la Fase 3:**

| Criterio | Objetivo | Resultado |
|---|---|---|
| 2560×1440 @ 72–90 estable por USB | sí | ✅ 30 min a 72 fps sin pérdidas; 90 fps también estable (40 s) |
| Decodificación p95 | < 10 ms | ✅ 5,1–5,6 ms a 1440p (6,5 ms a 2160p) |
| Recuperación de pérdidas | < 200 ms | ✅ 13–20 ms (simuladas) |
| 30 min por Wi-Fi | — | ⏸ aplazado (se usa cable) |

## 3. Problemas conocidos y límites de la medición

1. **La GPU se queda en un estado de bajo consumo (P5) con el patrón de prueba**: reloj de vídeo 967–1612 MHz frente a
   3090 MHz de máximo. Por eso GPU+NVENC tarda 6–9 ms a 1440p (y más a 72 que a 90 fps, porque con más carga la GPU
   sube de reloj). Con un juego, la GPU estará en P0 y se espera bastante menos: se medirá en la Fase 6. No he
   cambiado ajustes del driver ("Máximo rendimiento"), porque no los autorizaste.
2. **"Entregado" no es "fotón"**. Es el instante en que la imagen se entrega a la pantalla. En el S24,
   `OnFrameRenderedListener` devuelve exactamente la hora que se le pasa, así que no informa la presentación real.
   La presentación añade hasta un refresco (8,3 ms a 120 Hz) más la composición. En la Fase 4 se medirá con el
   `FrameTimeline` de Android.
3. **"Pose→entregado" (22–33 ms) aún no es la latencia de movimiento percibida**: sin reproyección en el teléfono,
   la imagen muestra la pose de hace ~25 ms. La Fase 4 corrige la rotación en cada refresco con la pose actual.
4. La conversión RGB→YUV la hace NVENC con su matriz por defecto: posibles diferencias leves de color (no se ha medido).
5. Vídeo por UDP (Wi-Fi) especificado pero no implementado.

## 4. Pruebas automáticas

| Conjunto | Resultado |
|---|---|
| C++ (doctest): las de la Fase 2 + Annex-B (HEVC/H.264) + canal de vídeo con teléfono simulado (enlace, sesión inválida, STREAM_CONFIG/ACK, frames de hasta 1,5 MB íntegros y en orden, REQUEST_KEYFRAME limitado a 1/100 ms, cierre) | **17 casos, 713 comprobaciones, 0 fallos** |
| Kotlin protocolo: + cabecera de vídeo ida y vuelta, extracción de csd HEVC (VPS+SPS+PPS) y H.264 (SPS, PPS) | **10/10** |
| Kotlin tracking | 11/11 |

## 5. Compilación y uso

Igual que en la Fase 2 (`cmake …`, `gradlew assembleDebug`). Nuevo:

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --start-app --seconds 30 --video 2560x1440@72 --bitrate 40000
```

Opciones: `--codec hevc|h264`, `--preset 1-7`, `--no-world-lock`, `--drop-every N` (pérdidas simuladas),
`--gpu-load N` (carga sintética de GPU). Matriz de mediciones completa:

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-video.ps1
```

Dependencias nuevas (incluidas en `windows/third_party`): `nv-codec-headers` n13.1.15.0 (MIT, requiere driver
≥ 610; el tuyo es 621.24) y las cabeceras de OpenVR SDK v2.15.6 (BSD-3, para la Fase 5).

## 6. Ajustes del teléfono cambiados (con tu permiso, para esta sesión)

Ahorro de energía desactivado, fluidez de movimiento Adaptable (120 Hz), pantalla encendida mientras esté conectado
por USB y la app fuera de la optimización de batería. Para volver a como estaba:

```powershell
powershell -ExecutionPolicy Bypass -File tools\phone-restore.ps1
```

## 7. Siguiente: Fase 4 — Visor Cardboard

Render OpenGL ES en el teléfono:
* malla de distorsión por ojo con el modelo radial de Cardboard;
* reproyección rotacional en cada refresco con la pose predicha;
* perfiles de visor (v1/v2 e importación del QR);
* el PC adapta el FOV del stream al del visor.
