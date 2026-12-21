# 03 · Plan de desarrollo

Regla general: una fase solo se declara terminada con **código compilable, instrucciones, pruebas ejecutadas con
resultados registrados, problemas conocidos y siguiente fase**. Si una prueba no se pudo ejecutar, se dice.

Hitos visibles para ti:

| Hito | Qué verás funcionando | Fase |
|---|---|---|
| H1 | Giras el teléfono y un cubo 3D gira igual en la app del PC, con Hz y latencia en pantalla | 2 |
| H2 | Un patrón de prueba estéreo generado en el PC aparece estable en el teléfono por USB y por Wi-Fi | 3 |
| H3 | Con el visor puesto ves el patrón con distorsión correcta y la imagen queda "fija" al girar la cabeza | 4 |
| H4 | SteamVR muestra "Cardboard Racing VR" como visor y su entorno se ve en el teléfono | 5 |
| H5 | Conduces en Assetto Corsa en VR | 6 |
| H6 | Conduces en ACC en VR | 7 |

---

## Fase 1 — Investigación y arquitectura ✅ (este entregable)

* Investigación de APIs (OpenVR 2.15.6), proyectos open source y requisitos de Android.
* Arquitectura, protocolo v1, plan, guía de entorno, guía de simuladores (borrador).
* Script de verificación del entorno y prueba del vector de protocolo.
* **Pendiente para empezar la Fase 2:** instalar las herramientas (ver [04-entorno-desarrollo](04-entorno-desarrollo.md))
  y activar la depuración USB en el S24.

## Fase 2 — Tracking 3DoF ✅ cerrada por USB (Wi-Fi aplazado: se usa cable) — ver [informe](FASE-2-informe.md)

Resultado medido en el S24: 200 Hz (GRV) / 477 Hz (fusión propia), latencia IMU→PC p50 7,0 / 4,2 ms, 0 pérdidas.

**Android**
1. Proyecto Gradle multi-módulo (`app`, `tracking`, `configuration`, `protocol`), Kotlin, minSdk 30
   (Android 11, necesario para `KEY_LOW_LATENCY`), targetSdk actual.
2. Activity apaisada, pantalla siempre encendida, modo inmersivo; `HIGH_SAMPLING_RATE_SENSORS`.
3. Lectura de `TYPE_GYROSCOPE`, `TYPE_ACCELEROMETER`, `TYPE_GAME_ROTATION_VECTOR`, `TYPE_ROTATION_VECTOR`,
   `TYPE_MAGNETIC_FIELD` a la máxima tasa; registro de tasas reales.
4. Fuentes de orientación seleccionables: (A) Game Rotation Vector del sensor hub; (B) fusión propia
   (integración de giroscopio + corrección de inclinación por acelerómetro, filtro tipo Mahony); (C) B +
   magnetómetro opcional para yaw.
5. Calibración inicial (sesgo del giroscopio con el teléfono quieto), recentrado (yaw / completo), sensibilidad
   por eje, inversión de ejes, filtro de vibración adaptativo de baja latencia (One-Euro) desactivable.
6. Conversión a convención OpenVR (§6 de la arquitectura) para `ROTATION_90` y `ROTATION_270`.
7. Cliente de red: control TCP + tracking (TCP por USB / UDP por Wi-Fi), PING/PONG, reconexión, IP manual y
   descubrimiento.
8. Lectura de modos de pantalla y capacidades de MediaCodec para el `HELLO` (se usarán en Fase 3).

**Windows**
1. Superbuild CMake (`windows/CMakeLists.txt`), MSVC x64, C++20.
2. `CardboardRacingVR.exe` con ImGui/D3D11: estado de conexión, selector USB/Wi-Fi, IP, emparejamiento.
3. Gestor ADB: detección del teléfono (`adb devices -l`), `adb reverse` de los 3 puertos, aviso si falta la
   autorización de depuración.
4. `tracking-server`: recepción, sincronización de reloj, estadísticas (Hz, jitter, latencia de un solo sentido,
   pérdidas).
5. Visor 3D de orientación (ejes + cubo) y gráficas en tiempo real.

**Pruebas**
* Unitarias C++ (doctest) y Kotlin (JUnit): serialización con los **vectores normativos** del protocolo, idénticos
  en ambos lados.
* Unitarias de fusión: datos sintéticos (giro constante conocido → cuaternión esperado), convergencia de la
  corrección de inclinación, recentrado.
* Integración: 10 min de streaming de tracking por USB y por Wi-Fi; se registran tasa, pérdidas, latencia p50/p95/p99.
* Manual: girar 90° en cada eje y comprobar la dirección en el PC; 10 min quieto para **medir** la deriva de yaw
  de cada fuente (A/B/C).

**Criterios de aceptación** (objetivos; si no se alcanzan se documenta el valor real)
* Tracking ≥ 200 Hz (≥ 400 Hz si el S24 lo permite) sin huecos > 20 ms.
* Latencia teléfono→PC p95: USB < 5 ms, Wi-Fi < 15 ms.
* Ejes correctos y recentrado funcional.

## Fase 3 — Streaming de vídeo ✅ por USB — ver [informe](FASE-3-informe.md)

Resultado medido: 1440p72 HEVC estable 30 min sin pérdidas; decodificación p95 5,1 ms; recuperación de pérdidas 13–20 ms.

**Windows**
1. `video-encoder`: NVENC con entrada D3D11 (cargando `nvEncodeAPI64.dll` en tiempo de ejecución; cabeceras
   `nv-codec-headers`, MIT). HEVC y H.264, preset de baja latencia, sin B-frames, CBR con VBV ≈ 1 frame, GOP
   infinito + intra-refresh, IDR bajo demanda.
2. Generador de **patrón de prueba estéreo** (shader D3D11): rejilla, contador de frames, marca de tiempo y una
   diferencia horizontal entre ojos para comprobar que cada mitad llega a su ojo.
3. Empaquetado `VIDEO_FRAME` (TCP) / `VIDEO_FRAGMENT` (UDP), control de bitrate, petición de keyframe.

**Android**
1. `video-decoder`: MediaCodec asíncrono → `Surface`, `KEY_LOW_LATENCY`, claves de fabricante,
   `KEY_PRIORITY = 0`; en este S24 (Snapdragon) se prefieren `c2.qti.hevc.decoder.low_latency` /
   `c2.qti.avc.decoder.low_latency` con `vendor.qti-ext-dec-low-latency.enable`. Se mantiene la ruta Exynos por
   si se usa otro teléfono.
2. Reensamblado UDP, descarte de frames incompletos, solicitud de IDR.
3. Render provisional: textura OES a pantalla completa, sin distorsión, en el hilo EGL con Choreographer.
4. Telemetría `PHONE_STATS`.

**Pruebas**
* 30 min estable por USB y por Wi-Fi en 1920×1080 y 2560×1440 a 60/72/90 fps; se registran tiempos de codificación,
  transporte, decodificación, frames perdidos y temperatura del teléfono.
* Latencia: marca de tiempo del patrón vs reloj del teléfono (vía offset PING/PONG); opcional, grabación a 240 fps
  de ambas pantallas.
* Corrupción: inyectar pérdida de paquetes (descartar 1 %) y comprobar la recuperación por IDR.

**Criterios**: 2560×1440 @ 72–90 fps estable por USB; decodificación p95 < 10 ms (objetivo); recuperación de
pérdidas < 200 ms.

## Fase 4 — Visor Cardboard ✅ implementado (falta tu prueba física con el visor) — ver [informe](FASE-4-informe.md)

1. `cardboard-renderer`: malla de distorsión por ojo (modelo polinómico radial de Cardboard), parámetros del visor
   (distancia entre lentes, pantalla-lente, línea base de la bandeja, FOV, coeficientes k1/k2).
2. **Reproyección rotacional** en cada vsync: rotación delta entre `renderOrientation` y la orientación actual
   predicha al instante de fotones.
3. Corrección cromática opcional (desplazamiento por canal), escala, separación, IPD, FOV.
4. Perfiles de visor compatibles con el formato de parámetros de Cardboard; importación por QR (decisión: Cardboard
   SDK Apache-2.0 o implementación propia + ZXing, se decide al empezar la fase).
5. Pantalla de calibración con vista previa en vivo y rejilla de ajuste.
6. Frecuencia de pantalla 60/120 Hz (según modos reales del S24), desacoplada del stream.

**Pruebas**: unitarias de la malla (ida y vuelta distorsión/inversa); prueba física con tu visor (rectas
rectas en la rejilla, fusión estéreo cómoda); medición de la latencia rotacional (IMU → render) en el teléfono.

## Fase 5 — Driver SteamVR ✅ funcional (dashboard resuelto con el mando virtual; juego probado en la Fase 6) — ver [informe](FASE-5-informe.md)

1. `driver_cardboardracing.dll` con OpenVR SDK 2.15.6 (BSD-3): provider, HMD, `IVRDisplayComponent`,
   `IVRDriverDirectModeComponent`.
2. Propiedades: modelo/fabricante, `Prop_DisplayFrequency_Float`, `Prop_SecondsFromVsyncToPhotons_Float`,
   `Prop_UserIpdMeters_Float`, FOV vía `GetProjectionRaw`, ojo→cabeza con IPD.
3. Texturas de intercambio, composición SBS (capas + overlays con alfa), keyed mutex, ranuras hacia el host.
4. Poses desde IPC (3DoF), historial y emparejamiento con `mHmdPose`, vsync virtual.
5. Manifiesto + `default.vrsettings`, registro con `vrpathreg adddriver` desde la app del PC.
6. Gestión de conflictos: desactivar PhoneVR/VRidge/iVRy o `forcedDriver` (**con tu confirmación**), restablecer el
   supersampling al 100 %.

**Pruebas**: `vrserver.txt` muestra el driver cargado y el HMD activado; `vrcmd` lista el dispositivo; la sala de
SteamVR y el ejemplo `hellovr` del SDK se ven en el teléfono con ojos distintos; tracking correcto; gráfica de
tiempos de frame de SteamVR.

## Fase 6 — Assetto Corsa ✅ AC jugable en el teléfono (falta medir conduciendo y tu prueba con el visor) — ver [informe](FASE-6-informe.md)

Content Manager → Ajustes → Assetto Corsa → Vídeo → *Rendering mode* = **OpenVR**; prueba en un circuito;
verificación de ambos ojos, escala (IPD/FOV), rendimiento, recentrado asignado a un botón del volante; perfiles
Performance/Balanced/Quality ajustados con datos reales.

## Fase 7 — Assetto Corsa Competizione

Instalación (no está instalado ahora), lanzamiento en modo SteamVR, ajustes de `engine.ini` y calidad, pruebas
de rendimiento con 8 GB de VRAM. Si resulta mucho más difícil, se documenta y se prioriza AC.

## Fase 8 — Pulido (opcional)

Instalador, arranque automático con SteamVR, bitrate dinámico por calidad de enlace, FEC si el Wi-Fi lo exige,
AV1 si mejora calidad sin subir latencia.

## Perfiles iniciales (propuesta; se ajustan con mediciones)

| Perfil | Frame total | Por ojo | fps juego | Códec | Bitrate USB / Wi-Fi |
|---|---|---|---|---|---|
| Performance | 1920×1080 | 960×1080 | 90 | HEVC | 30 / 25 Mbps |
| Balanced | 2560×1440 | 1280×1440 | 90 (72 si la GPU no llega) | HEVC | 50 / 40 Mbps |
| Quality | 3840×2160 (el S24 lo declara hasta 120 fps) | 1920×2160 | 60–72 | HEVC | 70 / 60 Mbps |

El decodificador de baja latencia del S24 declara un **tope de 70 Mbps**; ningún perfil lo supera. La pantalla
del S24 ofrece **60, 80 y 120 Hz** (no 90): el teléfono muestra a 120 Hz con reproyección sea cual sea el fps del
stream.
