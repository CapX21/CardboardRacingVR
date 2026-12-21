# Informe de la Fase 4 — Visor Cardboard

Fecha: 2026-11-30 · Estado: **implementado y medido en el S24 sin visor**. Pendiente tu prueba física con el visor
puesto (hito H3): calibración, nitidez estéreo y que la imagen quede "fija" al girar la cabeza.

## 1. Qué funciona

* **Render OpenGL ES propio en el teléfono** (hilo `crvr-gl`, sincronizado con la pantalla a 120 Hz):
  * MediaCodec decodifica a una `SurfaceTexture` (textura OES);
  * en cada refresco se dibuja cada ojo con una malla de distorsión de 40×40 vértices.
* **Modelo de lentes compatible con Cardboard**: polinomio radial en unidades tan-ángulo, FOV por ojo limitado por la
  pantalla y por el visor, y alineación del teléfono con la bandeja inferior, superior o centrada. Es implementación
  propia (módulo `android/cardboard`, Kotlin puro). Sigue el modelo documentado del SDK de Cardboard (Apache-2.0),
  pero no usa su código ni su NDK.
* **Perfiles de visor:**
  * Cardboard v2 (por defecto) y v1, con los valores de referencia publicados por Google;
  * "Sin lentes" (vista plana);
  * personalizado, guardado en el mismo formato protobuf que los QR de visores (`ViewerParams.toUrl()/fromUrl()`).
* **Reproyección rotacional en cada refresco**:
  * la orientación actual del teléfono se predice al instante de presentación previsto con la velocidad angular
    (máximo 50 ms);
  * el shader aplica la rotación M = R_frame⁻¹·R_actual a cada dirección antes de leer el frame.
* **Render "justo a tiempo"**: con Android 13+ se usa el `FrameTimeline` (`Choreographer.postVsyncCallback`). Se espera
  hasta poco antes del plazo del frame para leer la pose más reciente, y se fija `eglPresentationTimeANDROID`.
* **El PC adapta el FOV del stream al visor**: el teléfono informa del FOV por `SET_PARAM viewer.fov*` y el PC
  renderiza ese FOV más un 10 % de margen para la reproyección. Para el S24 con el perfil v2: 60° / 50,4° / 50,5° /
  53,2° (izquierda, derecha, abajo, arriba del ojo izquierdo).
* **Calibración con el visor puesto, desde el PC**:
  * tarjeta "Visor" de la app de escritorio, con sliders de separación de lentes, distancia pantalla–lente,
    bandeja–lente, k1 y k2;
  * rejilla de rectas en el espacio virtual y marca roja en el centro de cada lente; es el mismo criterio que usa
    Google para calibrar visores;
  * también se puede elegir el perfil y activar o desactivar la reproyección.
  El teléfono aplica cada cambio al instante y lo guarda.

Captura real de la pantalla del S24 (perfil v2, rejilla activada, stream 1440p72):
`tests/measurements/capturas/2026-11-30-fase4-visor-v2-calibracion.png`.

## 2. Mediciones (S24, 120 Hz, stream 2560×1440 @ 72 HEVC 40 Mbps, USB)

| Métrica | Game Rotation Vector | Fusión propia |
|---|---|---|
| Frecuencia de la pantalla del visor | 120 Hz | 120 Hz |
| Render del visor (CPU+GPU por refresco), p95 | 1,8–2,1 ms | 1,8 ms |
| Inicio del render → presentación prevista (cola de Android) | 12,0 ms | 12,0 ms |
| **Muestra de tracking usada → presentación prevista** | 19,5 ms (p95 22) | **15,8 ms (p95 16,9)** |
| Inicio del frame en el PC → primera presentación prevista | 28,5 ms (p95 32) | 28,2 ms (p95 32,5) |

* "Muestra de tracking → presentación" es lo que tiene que cubrir la predicción. Antes del render "justo a tiempo"
  era 23,7 ms.
* La cola de Android de unos 12 ms (1,5 refrescos) es el mínimo que ofrece el sistema: elegir la línea de tiempo más
  temprana del `FrameTimeline` no la reduce. Bajar de ahí exigiría render en búfer frontal
  (`EGL_ANDROID_front_buffer_auto_refresh`), lo que queda como mejora futura.
* Con la reproyección, la rotación de la cabeza se corrige con la pose del teléfono de hace ~16–20 ms más la
  predicción, en vez de con la pose de hace ~28 ms que usó el PC.
* "Presentación prevista" es la hora que da el `FrameTimeline` de Android, no una medición óptica.

## 3. Pruebas automáticas

* `android/cardboard` (JVM): **8/8**:
  * ida y vuelta de la distorsión;
  * tamaño de la pantalla del S24, centros de lente y FOV en espejo y limitado;
  * correspondencia pantalla↔dirección;
  * malla;
  * reproyección de un giro de yaw (desplazamiento esperado de tan 10°), identidad y "detrás";
  * predicción con velocidad angular, con límite de 50 ms;
  * perfil protobuf/URL de ida y vuelta.
* El resto sigue igual: C++ 17/713 y Kotlin 21.

## 4. Problemas conocidos

1. **Sin prueba física todavía**. Los valores v1/v2 son de referencia y tu visor puede ser distinto: hay que calibrarlo.
2. La importación de perfiles por QR no lee la cámara. Acepta la URL del QR (`…/cardboard/cfg?p=…`) por el parámetro
   `viewer.profile=url:…`. El lector de QR con cámara, con ZXing (Apache-2.0), queda para el pulido.
3. El HUD de texto sobre la imagen ocupa la parte superior. Con el visor queda casi fuera del campo visible; se puede
   ocultar volviendo a la interfaz.
4. Sin corrección cromática (aberración de color de las lentes): planificada como opcional.
5. La fuente de tracking por defecto sigue siendo Game Rotation Vector, que casi no deriva. La fusión propia da 3,7 ms
   menos de latencia pero deriva 0,13°/min. Elígela tú tras probar con el visor (se cambia desde el PC o el teléfono).

## 5. Cómo probarlo mañana

1. En el PC: `CardboardRacingVR.exe` → "Enviar patrón de prueba al teléfono" (1440p · 72 fps).
2. Mete el teléfono en el visor (parte superior a la izquierda, o cambia la orientación en la app).
3. En la tarjeta "Visor", activa "Rejilla de calibración" y ajusta:
   * entre lentes, hasta que las marcas rojas se fundan en una;
   * bandeja–lente, hasta que queden centradas;
   * k1/k2, hasta que las rectas sean rectas.
4. Desactiva la rejilla y gira la cabeza: la esfera de la rejilla debe quedarse quieta. Compara con la reproyección
   desactivada.
