# Cámaras simultáneas en el Galaxy S24 (prueba del 2026-12-21)

Pregunta: ¿se puede usar la ultra gran angular (para Depth Anything V2) mientras ARCore usa la cámara principal?
**Sí, a 30 fps, con ARCore en modo de cámara compartida.** Medido en un SM-S921U con ARCore 1.58.

| Vía | Resultado |
|---|---|
| Abrir principal y ultra por separado (Camera2) | No: `MAX_CAMERAS_IN_USE` |
| ARCore normal y luego la ultra | No: la ultra no abre (`MAX_CAMERAS_IN_USE`) |
| Ultra y luego ARCore normal | No: ARCore se queda a 0 fps |
| ARCore compartida + física 2, petición de ARCore | Las dos a 30 fps, pero la ultra llega **recortada** al campo de la principal |
| Igual, con recorte o zoom solo para la física 2 | El teléfono lo ignora |
| Igual, con zoom 0,6 para todo | Ultra entera, pero **ARCore también recibe la ultra** |
| **ARCore atada a la física 5 + física 2, zoom 0,6** | **ARCore en la principal y ultra entera, ambas a 30 fps** |

Cámaras: lógica 0 = físicas 2 (ultra, 101° de ancho), 5 (principal, 73°) y 6 (tele, 29°).

## Cómo se hace

1. `Session(ctx, EnumSet.of(Session.Feature.SHARED_CAMERA))`.
2. En la sesión de captura, `setPhysicalCameraId("5")` en las superficies de ARCore y `"2"` en la propia.
3. Tras `session.resume()`, que pone su propia petición, sustituirla por otra con `CONTROL_ZOOM_RATIO = 0.6` y 30 fps fijos.
4. Al cerrar: pausar ARCore, cerrar la sesión de captura y el dispositivo, **esperar a los dos `onClosed`** (~0,5 s) y solo
   entonces `Session.close()`. Si no, ARCore se cae (SIGSEGV en `nativeSharedCameraCaptureSessionClosed`).

Está integrado en el modo RA: `UltraWide.kt` y `ArCamera.kt` (MODO-ESCRITORIO.md, "Cámaras del fondo"). Ahí el paso 3 copia
los ajustes de la petición de ARCore y cambia solo el zoom, y se repite si ARCore la vuelve a poner.

## Que las dos imágenes casen

La calibración que publica el teléfono no basta. Correcciones del SM-S921 (`UltraWide.Correction`; otros modelos usan los
valores publicados):

- **Óptica de la principal.** Focal, distorsión y giro cambian con el enfoque. Medidos con un tablero en el monitor del PC:
  10 capturas, 6 enfoques (0,1–4,4 dioptrías), ~200 esquinas. Error mediano entre cámaras: de 1,4–2,0 px a 0,24–0,76 px
  (0,24–0,88 px en la mitad no usada para el ajuste).
- **Hora de las imágenes.** Android da la misma hora a las dos, pero la principal enseña la escena unos 40–44 ms más nueva
  (medido con una bola que oscila en el monitor, en varios arranques). La hora buena es la de la ultra: enseña lo que el PC
  dibujó 24–26 ms antes, lo normal en un monitor; la de la principal quedaría antes de dibujarse. Por eso la imagen de la
  ultra se empareja con la de la principal de su mismo instante (quedan ~11 ms) y se coloca con la pose interpolada.
- **Giro fino.** Con el relieve activo, `CameraRig.refine` corrige en marcha los giros x y z; el horizontal sale solo de la calibración.

Sin explicar: con unas capturas anteriores en papel, con el teléfono tumbado, esta calibración ajusta peor que la primera.
Se eligió la del monitor porque ahí el teléfono estaba de pie, como en el visor. En la escena de prueba el error en marcha es de
0,8–1,1 px, no menor que antes (0,6–0,9 px); con el teléfono movido a otra vista, 1,5–1,6 px.

## Límites

- ARCore solo da 30 fps en modo compartido. No se pierde nada: en este teléfono el modo normal también va a 30.
- Sustituir la petición de ARCore no es un uso documentado: una actualización de ARCore o de Samsung podría romperlo.
- Sin comprobar: precisión del 6DoF en movimiento, y calor en sesiones largas.

## Repetir la prueba

Solo está en la versión de depuración (`android/app/src/debug`). No guarda imágenes.

    adb shell am start -n com.cardboardracing.vr/.camprobe.CameraProbeActivity --ez detalle true --es via F
    adb logcat -s CRVR-camprobe

Sin `--ez detalle true` prueba las vías básicas; `via` admite L, M, A, Z, C, P y F (se pueden juntar).
