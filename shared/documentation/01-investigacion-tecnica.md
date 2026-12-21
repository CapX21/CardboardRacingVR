# 01 · Investigación técnica (Fase 1)

Fecha: 2026-11-29. Todo lo marcado como **verificado** se comprobó contra la fuente indicada. Lo marcado como
**estimación** es un objetivo de ingeniería que se medirá en fases posteriores; no es un resultado.

---

## 0. Hechos verificados que condicionan el diseño

### 0.1 SteamVR / OpenVR (verificado en `openvr_driver.h`, OpenVR SDK **v2.15.6**)

| Interfaz / propiedad | Versión / valor | Uso en el proyecto |
|---|---|---|
| `IServerTrackedDeviceProvider` | `_004` | Punto de entrada del driver (`HmdDriverFactory`) |
| `ITrackedDeviceServerDriver` | `_005` | El HMD virtual |
| `IVRDisplayComponent` | `_003` | Resolución recomendada, viewport por ojo, `GetProjectionRaw` (FOV), distorsión (identidad) |
| `IVRDriverDirectModeComponent` | `_009` | `CreateSwapTextureSet`, `SubmitLayer`, `Present(syncTexture)`, `PostPresent`, `GetFrameTiming` |
| `IVRServerDriverHost` | `_006` | `TrackedDeviceAdded`, `TrackedDevicePoseUpdated`, `VsyncEvent`, `SetDisplayEyeToHead`, `SetDisplayProjectionRaw` |
| `IVRVirtualDisplay` | `_002` | Alternativa (recibe el backbuffer final). **Descartada**, ver §3 |
| `Prop_DisplayFrequency_Float` | 2002 | Frecuencia del "panel" virtual (= fps del juego) |
| `Prop_SecondsFromVsyncToPhotons_Float` | 2001 | Retardo vsync→fotones para la predicción de SteamVR |
| `Prop_UserIpdMeters_Float` | 2003 | IPD |
| `Prop_DriverDirectModeSendsVsyncEvents_Bool` | 2043 | El driver marca el ritmo de vsync |
| `Prop_GraphicsAdapterLuid_Uint64` | 2045 | Según ALVR, **ignorada** en drivers DirectMode (ver riesgo R1) |

Datos clave de `SubmitLayerPerEye_t`: por cada capa y ojo llegan `hTexture` (textura compartida D3D11),
`bounds`, `mProjection` y **`mHmdPose`, la pose exacta con la que el juego renderizó**. Esto permite
(a) asociar cada frame con la muestra de tracking que lo originó y medir latencia, y (b) hacer reproyección
rotacional exacta en el teléfono.

`DriverPose_t`: orientación `qRotation`, `vecAngularVelocity` (rad/s), `poseTimeOffset`, `vecPosition`
(metros, +X derecha, +Y arriba, −Z adelante). Para 3DoF real la posición se deja fija.

### 0.2 Proyectos existentes (verificado en sus repositorios, nov-2026)

| Proyecto | Licencia | Estado | Relevancia |
|---|---|---|---|
| **ALVR** (`alvr-org/ALVR`) | MIT | Activo (commits nov-2026). Última release v20.14.1 (jul-2025). Rust 69 % + C++ 29 %. Modo cable integrado (ADB incluido) desde v20.12 | **Referencia principal.** Su driver Windows usa `IVRDriverDirectModeComponent`, texturas compartidas D3D11, historial de poses y NVENC. Su compatibilidad con teléfonos (vía PhoneVR) figura como "funciona en algunos smartphones, poco probado" |
| **PhoneVR** (`PhoneVR-Developers/PhoneVR`) | **GPL-3.0** | Última release v2.0.0-beta (may-2024), último commit nov-2024. Solo compatible con ALVR **v20.8.0** | Cliente Cardboard sobre ALVR. Su propia tabla indica ~150 ms de latencia media con servidor ALVR. **No se reutiliza código** (GPL contaminaría el proyecto) |
| **Google Cardboard SDK** (`googlevr/cardboard`) | Apache-2.0 | Mantenido, v1.36.0 (oct-2026) | Modelo de distorsión de lentes y formato de perfil de visor (QR). Se reutiliza el **modelo matemático** (o la librería, decisión en Fase 4) |
| **Moonlight Android** | GPL-3.0 | Activo | Referencia de claves de baja latencia de MediaCodec por fabricante (dato técnico, no se copia código) |
| VRidge / iVRy / Trinus | Comerciales | — | Ya probados en este PC (sus drivers siguen registrados, ver R2) |

### 0.3 Este PC (verificado con `tools/check-environment.ps1` y consultas del sistema)

* RTX 5070 Laptop 8 GB, driver 621.24, `nvEncodeAPI64.dll` presente → NVENC disponible.
* **iGPU AMD Radeon 610M presente** (portátil híbrido) → riesgo R1.
* SteamVR 2.18.4 instalado. Assetto Corsa instalado. **ACC no instalado**.
* Drivers VR de terceros registrados: `phonevr` (en `SteamVR\drivers`), VRidge (external_drivers), sección `driver_ivry`.
* `steamvr.vrsettings`: `supersampleManualOverride = true`, `supersampleScale = 3.0` (300 %) → riesgo R3.
* Wi-Fi 6E MediaTek MT7922 a 160 MHz (866 Mbps de enlace). Ethernet desconectado.
* **No hay** MSVC, CMake, Git, JDK, Android SDK ni adb. Hay que instalarlos antes de la Fase 2.
* **Teléfono conectado por USB** en modo "Transferencia de archivos / Android Auto": Windows lo muestra con el
  nombre de dispositivo "S24Plus" (VID 04E8, PID 6860), pero **el usuario confirma que es un Galaxy S24 normal**
  (el nombre está mal puesto en el teléfono). Expone la **interfaz ADB**, así que la depuración USB ya está activada.
  El modelo exacto (`SM-S921x`) se leerá con `adb` en cuanto esté instalado.

### 0.4 Android (verificado en documentación oficial / AOSP)

* Desde Android 12, los sensores de movimiento están **limitados a 200 Hz** salvo que la app declare
  `android.permission.HIGH_SAMPLING_RATE_SENSORS` (permiso normal, se concede al instalar).
* `MediaFormat.KEY_LOW_LATENCY` (Android 11+, `FEATURE_LowLatency`) para decodificación de baja latencia.
  Claves de fabricante conocidas: Qualcomm `vendor.qti-ext-dec-low-latency.enable` y
  `vendor.qti-ext-dec-picture-order.enable`; Exynos `vendor.rtc-ext-dec-low-latency.enable`.
* El Galaxy S24 lleva **Exynos 2400 o Snapdragon 8 Gen 3 según región**; la app detectará el decodificador
  (`c2.exynos.*` / `c2.qti.*`) y aplicará las claves correspondientes.
* **Datos leídos del propio teléfono por adb** (detalle en `tests/measurements/2026-11-29-s24-capacidades.md`):
  * Modelo **SM-S921U**, **Snapdragon 8 Gen 3 (SM8650)**, Android 16 (API 36).
  * Pantalla **2340 × 1080** con modos de **120, 80 y 60 Hz**. **No existe modo de 90 Hz**.
  * Giroscopio y acelerómetro hasta **416 Hz**; Game Rotation Vector hasta **200 Hz**; magnetómetro 100 Hz.
  * Decodificadores dedicados de baja latencia `c2.qti.{hevc,avc,av1}.decoder.low_latency`, con **tope declarado
    de 70 Mbps** y capacidad de 3840×2160 a 120 fps.

---

## 1. ¿Cuál es la arquitectura más viable para convertir Android en un HMD compatible con SteamVR?

**Un driver OpenVR propio en modo DirectMode + un proceso host en el PC + una app Android que hace
distorsión y reproyección localmente.**

```
Juego (AC/ACC) ──OpenVR──► vrcompositor ──SubmitLayer/Present──► driver_cardboardracing.dll (vrserver.exe)
                                                                   │ textura SBS compartida (GPU, sin copia a CPU)
                                                                   ▼
                                            Cardboard Racing VR PC (host): NVENC → paquetes → USB/Wi-Fi
                                                                   │
Teléfono: IMU ──tracking 3DoF──► host ──IPC──► driver ──pose──► SteamVR ──► juego renderiza 2 ojos reales
Teléfono: MediaCodec (HW) → GLES: reproyección rotacional + distorsión Cardboard → pantalla 120 Hz
```

Por qué así:

1. **SteamVR es el punto común de AC y ACC.** AC soporta OpenVR de forma nativa ("Rendering mode: OpenVR").
   ACC usa el plugin SteamVR de Unreal Engine 4 (OpenVR); OpenXR solo es posible con capas de traducción como
   OpenComposite. Un HMD de SteamVR cubre los dos juegos con el mismo código.
2. **El juego renderiza las dos perspectivas.** SteamVR le pide al juego dos imágenes con proyecciones y
   transformaciones ojo→cabeza distintas (las que declara nuestro driver). No hay duplicación de pantalla.
3. **La distorsión y la reproyección van en el teléfono**, que es quien conoce la orientación más reciente y
   la óptica del visor. El PC envía las imágenes por ojo sin distorsionar.

**OpenXR evaluado y descartado:** convertir esto en un runtime OpenXR exigiría implementar sesiones, swapchains
y compositor completos (un proyecto del tamaño de Monado) y ninguno de los dos juegos usa OpenXR de forma
nativa. No aporta ventaja real.

## 2. ¿Driver OpenVR propio o adaptar una solución open source?

**Driver propio y ligero, usando ALVR (MIT) como referencia técnica.** Motivos:

| Opción | Ventajas | Inconvenientes | Decisión |
|---|---|---|---|
| Fork de ALVR | Probado, NVENC, cable | ~70 % Rust; diseñado para Quest/Pico/OpenXR; cliente Android basado en OpenXR; PhoneVR solo funciona con ALVR 20.8 | No |
| PhoneVR | Ya es "teléfono como HMD" | **GPL-3**, sin cambios desde 2024, latencia ~150 ms según su README | No |
| **Propio (C++/Kotlin)** | Alcance reducido (1 teléfono, 3DoF, NVIDIA, Windows); control total de latencia, ritmo de frames, distorsión y UI | Hay que resolver bien la integración con el compositor | **Sí** |

El riesgo de la opción propia (detalles del compositor de SteamVR) se reduce siguiendo los patrones que ALVR ya
validó: texturas creadas por el driver en `CreateSwapTextureSet`, `AcquireSync` sobre la textura de
sincronización en `Present`, búsqueda de la pose por comparación de matrices, ritmo de vsync en `PostPresent`.
Al ser MIT, se pueden reutilizar fragmentos citando la licencia.

## 3. ¿Cómo se captura el renderizado estereoscópico del simulador?

Sin captura de pantalla. Con `IVRDriverDirectModeComponent`:

1. `CreateSwapTextureSet`: el compositor pide texturas; el **driver las crea** en su dispositivo D3D11 (3 por
   conjunto, compartibles) y devuelve los handles.
2. Cada frame, el compositor llama a `SubmitLayer` una vez por capa con **una textura por ojo**, sus `bounds`
   y la `mHmdPose` usada para renderizar.
3. `Present(syncTexture)`: el driver adquiere el *keyed mutex* de la textura de sincronización, compone las
   capas en una **textura side-by-side** (ojo izquierdo | ojo derecho) y la libera.
4. El host abre esa textura (mismo adaptador GPU) y NVENC la codifica **directamente desde D3D11**
   (conversión RGB→YUV en el propio NVENC, sin pasar por la CPU).

`IVRVirtualDisplay` se descarta: entrega un único backbuffer ya compuesto por el compositor, sin la pose por
capa, y perderíamos la reproyección exacta en el teléfono.

**Consecuencia importante (comentario en el código de ALVR):** con DirectMode, SteamVR **no aplica su
reproyección asíncrona ni Motion Smoothing**. Si el juego pierde frames, la única red de seguridad es la
reproyección del teléfono. Por eso es un requisito de la Fase 4, no un extra.

## 4. ¿Cómo transmitir vídeo por USB sin depender de Wi-Fi?

| Método | Transporte | Requisitos | Ventajas | Limitaciones | Uso |
|---|---|---|---|---|---|
| **ADB reverse** (`adb reverse tcp:P tcp:P`) | TCP sobre el canal USB de adb | Depuración USB activada + adb en el PC | Cero configuración de red; el PC lo prepara solo; funciona con USB-C↔C y A↔C | **Solo TCP** (adb no reenvía UDP); requiere modo desarrollador | **Modo USB principal** |
| Anclaje USB (USB tethering) | Interfaz de red real (RNDIS/NCM) | Activarlo a mano en Ajustes (una app normal no puede activarlo) | Admite UDP, no requiere modo desarrollador | Windows puede enrutar Internet por el móvil (gestionar métrica); paso manual cada vez | Modo USB alternativo |
| Android Open Accessory + libusb | USB bulk crudo | Driver WinUSB en el PC | Sin modo desarrollador | Mucho más complejo; instalación de drivers | No (por ahora) |

Diseño: el teléfono siempre es **cliente** y el PC **servidor**. En USB el teléfono conecta a `127.0.0.1` y
`adb reverse` lo lleva al PC; en Wi-Fi conecta a la IP descubierta. Por USB los tres canales (control,
tracking, vídeo) van en **conexiones TCP separadas** (`TCP_NODELAY`) para que un frame grande no retrase el
tracking. Sobre un cable sin pérdidas, TCP no penaliza la latencia de forma apreciable. El rendimiento real de
adb con el S24 se medirá en la Fase 3 (necesitamos ~6–12 MB/s para 50–100 Mbps).

## 5. ¿Qué latencia realista podemos conseguir? (**estimación**, se medirá)

| Etapa | USB (ADB) | Wi-Fi 6/6E |
|---|---|---|
| Muestra IMU → PC | 1–3 ms | 3–10 ms (+ jitter) |
| Render del juego a 90 fps | ~11 ms | ~11 ms |
| Compositor + composición SBS | 1–3 ms | 1–3 ms |
| NVENC HEVC 2560×1440 | 3–6 ms | 3–6 ms |
| Envío del frame (60–150 KB) | 2–5 ms | 3–15 ms (+ jitter) |
| Decodificación MediaCodec | 4–10 ms | 4–10 ms |
| Espera a vsync + render + barrido (120 Hz) | 8–16 ms | 8–16 ms |
| **Total foto-a-fotón sin reproyección** | **≈ 35–55 ms** | **≈ 40–75 ms** |
| **Latencia rotacional percibida con reproyección en el teléfono** | **≈ 12–20 ms** | ≈ 12–20 ms |

La cifra que importa para el mareo es la rotacional: al girar la cabeza, el teléfono reorienta la última imagen
con su IMU en cada vsync. El movimiento dentro del juego (el coche) sí llega con la latencia total. Se medirá
con marcas de tiempo en el reloj del propio teléfono (la muestra de tracking viaja ida y vuelta con el frame), sin
depender de sincronizar relojes.

## 6. Limitaciones de un visor Cardboard 3DoF para conducción

* **Sin posición (3DoF real).** Inclinarse hacia el parabrisas o asomarse por el pilar A no mueve la cámara;
  no hay paralaje con movimientos laterales. Puede ser incómodo para algunas personas. Habrá un **modelo de
  cuello opcional, desactivado por defecto y etiquetado como estimación**: no es tracking posicional.
* **Deriva de guiñada.** Sin magnetómetro, el yaw deriva lentamente. El magnetómetro es poco fiable junto a una
  base de volante direct drive (imanes potentes), un chasis de acero o el propio portátil. Solución: recentrado
  rápido (botón en el teléfono, tecla o botón del volante desde el PC) y, opcionalmente, recentrado automático.
* **Plataformas de movimiento:** si el asiento se mueve, la IMU del teléfono lo interpreta como giro de cabeza.
  No hay compensación en este alcance.
* **Óptica:** FOV típico 80–100°, zona nítida pequeña, aberración cromática, sin ajuste mecánico de IPD en
  muchos visores. La calibración por software compensa parcialmente.
* **Pantalla:** 2340×1080 → unos 1170×1080 por ojo, de los que el círculo de la lente usa menos. OLED sin modo
  de baja persistencia: algo de desenfoque al girar rápido (mejor a 120 Hz).
* **Térmica y batería:** decodificar + 120 Hz + brillo alto + carga por USB calienta el teléfono; se vigilará con
  la API de estado térmico y se mostrará en el PC.
* **A favor:** conducir es sentado, con volante y pedales; no necesitas mandos. Es uno de los mejores usos
  posibles de un 3DoF.

## 7. ¿Qué alternativa ofrece mejores resultados con este hardware?

Configuración objetivo (a validar en Fases 3–6):

* **USB-C con ADB reverse**, HEVC, **2560×1440 total (1280×1440 por ojo)** a 72–90 fps, ~50 Mbps.
* Pantalla del teléfono a **120 Hz con reproyección rotacional en cada vsync**, desacoplada de los fps del stream.
* Tracking con `GAME_ROTATION_VECTOR` del sensor hub (o fusión propia giroscopio+acelerómetro, se comparan en
  Fase 2), con recentrado rápido.
* **Assetto Corsa primero** (OpenVR nativo, más ligero); ACC después (más exigente para una GPU de 8 GB en VR).
* La NVIDIA debe ser la GPU del compositor (modo MUX "solo dGPU"/Ultimate en Armoury Crate o preferencia de alto
  rendimiento para los ejecutables de SteamVR).

Sobre las resoluciones pedidas: 3840×2160 total son 8,3 MP, 3,3 veces los píxeles del panel del S24 (2,5 MP).
Aporta poco y puede superar la capacidad del decodificador a 90 fps. Solo se ofrecerá si el teléfono la anuncia
como soportada (`VideoCapabilities.areSizeAndRateSupported`). Un frame algo mayor que el panel sí tiene sentido,
porque la distorsión de barril amplía el centro de la imagen: por eso 2560×1440 es el punto de partida.

Comparación honesta: un visor autónomo usado (Quest 2/3) con ALVR daría 6DoF y mejor óptica. Este proyecto
apuesta por exprimir el S24; si tras la Fase 4 la comodidad no es aceptable, se documentará con datos.

---

## Riesgos identificados

| ID | Riesgo | Mitigación |
|---|---|---|
| R1 | Portátil híbrido: el compositor puede abrir la iGPU y fallar al compartir texturas con nuestro dispositivo NVIDIA | MUX en modo dGPU, o preferencia "Alto rendimiento" para `vrserver.exe`/`vrcompositor.exe`; el driver comprueba el adaptador y muestra un error claro |
| R2 | PhoneVR, VRidge e iVRy registrados pueden competir por ser el HMD | Desactivarlos en SteamVR (con tu permiso) o forzar nuestro driver (`forcedDriver`) en la Fase 5 |
| R3 | Supersampling manual al 300 % en SteamVR | Volver a 100 % para nuestro HMD; la resolución se controla desde nuestra app |
| R4 | Sin reproyección de SteamVR en DirectMode | Reproyección rotacional en el teléfono (Fase 4) |
| R5 | Decodificador del S24 con buffering interno (sobre todo Exynos) | Claves de baja latencia por fabricante; medir; H.264 como alternativa |
| R6 | Deriva de yaw / magnetómetro perturbado | Game Rotation Vector + recentrado; magnetómetro opcional |
| R7 | Rendimiento de adb por USB | Medir en Fase 3; alternativa USB tethering (UDP) |
| R8 | Temperatura del teléfono | Telemetría térmica, perfiles con menos bitrate/resolución |

## Fuentes consultadas

* OpenVR SDK v2.15.6 — `headers/openvr_driver.h`: https://github.com/ValveSoftware/openvr
* ALVR (MIT): https://github.com/alvr-org/ALVR — `alvr/server_openvr/cpp/alvr_server/HMD.cpp`, `PoseHistory.cpp`,
  `platform/win32/OvrDirectModeComponent.cpp`, `VideoEncoderNVENC.cpp`; wiki "ALVR wired setup"
* PhoneVR (GPL-3.0): https://github.com/PhoneVR-Developers/PhoneVR
* Google Cardboard SDK (Apache-2.0): https://github.com/googlevr/cardboard
* Android: Sensors Overview (rate limiting) https://developer.android.com/develop/sensors-and-location/sensors/sensors_overview ;
  Low-latency MediaCodec https://source.android.com/docs/core/media/low-latency-media
* Moonlight Android `MediaCodecHelper.java` (claves de baja latencia por fabricante)
* Assetto Corsa VR: guía CSP/CM (github.com/Raptyyy/rapty_ac_vr_guide), content-manager.org/vr-setup
* ACC VR: guía de rendimiento SteamVR (Steam Community 2606988229) y reportes de OpenXR vía OpenComposite
