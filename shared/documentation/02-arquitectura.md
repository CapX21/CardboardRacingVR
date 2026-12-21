# 02 · Arquitectura técnica

Estado: **diseño (Fase 1)**. Las secciones marcadas "validar" dependen de pruebas en hardware real.

## 1. Vista general de procesos

```
┌──────────────────────────── PC Windows 11 ───────────────────────────────────────────────┐
│                                                                                           │
│  acs.exe / AC2-Win64-Shipping.exe (juego)                                                 │
│        │ OpenVR: WaitGetPoses() + Submit(ojo izq, ojo der)                                │
│        ▼                                                                                  │
│  vrcompositor.exe ──SubmitLayer/Present──►  vrserver.exe                                  │
│                                             └─ driver_cardboardracing.dll   (C++20)       │
│                                                 · HMD virtual (Display + DirectMode)      │
│                                                 · compone SBS en textura compartida       │
│                                                 · publica poses en SteamVR                │
│                                                        ▲            │                     │
│                               memoria compartida + eventos (IPC)    │ handle de textura   │
│                                                        │            ▼                     │
│  CardboardRacingVR.exe  ("Cardboard Racing VR PC", proceso host, C++20 + Dear ImGui)      │
│     · UI · sesión · ADB · descubrimiento · tracking-server · video-encoder (NVENC)         │
│     · telemetría (NVML: temperatura GPU)                                                  │
│                 │ control (TCP) · tracking (UDP/TCP) · vídeo (UDP/TCP)                     │
└─────────────────┼─────────────────────────────────────────────────────────────────────────┘
                  │  USB: adb reverse (TCP)   |   Wi-Fi / anclaje USB: TCP + UDP
┌─────────────────┼──────────────── Galaxy S24 (Android) ───────────────────────────────────┐
│  Cardboard Racing VR Mobile (Kotlin)                                                      │
│     · tracking: SensorManager → fusión 3DoF → envío ~200–500 Hz                           │
│     · video-decoder: MediaCodec HW → SurfaceTexture (OES)                                 │
│     · cardboard-renderer: GLES 3 en cada vsync (120 Hz): reproyección + distorsión         │
│     · configuration: perfiles de visor, calibración, ajustes                              │
└───────────────────────────────────────────────────────────────────────────────────────────┘
```

### Por qué el host está separado del driver (ADR-04)

* El driver se ejecuta **dentro de `vrserver.exe`**: un fallo ahí tumba SteamVR. Se mantiene fino.
* Las Fases 2 y 3 (tracking y streaming) se prueban **sin SteamVR**: el host puede emitir un patrón de prueba
  estéreo. El mismo código del host sigue sirviendo en la Fase 5.
* El coste de cruzar procesos es pequeño: la imagen no se copia, solo se pasa un handle de textura GPU y una
  señal (estimación < 0,5 ms, se medirá).

## 2. Componentes y responsabilidades

| Carpeta | Artefacto | Responsabilidad |
|---|---|---|
| `windows/steamvr-driver` | `driver_cardboardracing.dll` + `driver.vrdrivermanifest` + `resources/settings/default.vrsettings` | `HmdDriverFactory`, provider, dispositivo HMD, `IVRDisplayComponent`, `IVRDriverDirectModeComponent`, hilo de poses, vsync virtual |
| `windows/common` | lib estática | Layout de memoria compartida (`crvr_ipc.h`), log, matemáticas de cuaterniones, reloj QPC |
| `windows/tracking-server` | lib estática `crvr_tracking_server` + `crvr_probe.exe` | Sesión completa del PC (control, tracking TCP/UDP, descubrimiento, emparejamiento), sincronización de reloj (PING/PONG), estadísticas, grabación CSV. Se agrupa aquí para que las pruebas y la herramienta de consola usen el mismo código que la app |
| `windows/video-encoder` | lib estática | NVENC con entrada D3D11, H.264/HEVC, control de bitrate, IDR bajo demanda, intra-refresh |
| `windows/desktop-app` | `CardboardRacingVR.exe` | UI ImGui, gestor de sesión, ADB (`adb devices`, `adb reverse`), descubrimiento, empaquetado de vídeo, estadísticas, lanzadores (SteamVR/AC/ACC), NVML |
| `windows/configuration` | JSON | Ajustes por defecto, perfiles Performance/Balanced/Quality |
| `shared/protocols` | spec + `crvr_protocol.h` + Kotlin | Protocolo binario v1, vectores de prueba comunes |
| `android/app` | APK | Activity única (landscape, pantalla siempre encendida, inmersivo), UI de conexión/calibración, ciclo de sesión y reconexión |
| `android/tracking` | módulo Android | Sensores, fusión, calibración, recentrado, filtros |
| `android/video-decoder` | módulo Android | MediaCodec asíncrono de baja latencia, consulta de capacidades |
| `android/cardboard-renderer` | módulo Android | Hilo EGL, Choreographer, mallas de distorsión, reproyección, corrección cromática, overlay de estadísticas |
| `android/configuration` | módulo Android | Perfiles de visor (compatibles con el formato de parámetros de Cardboard), ajustes persistentes |

## 3. Flujo de un frame (ciclo de vida)

```
t0  Teléfono: muestra IMU (timestamp en reloj del teléfono)            ── TRACKING ──►  host
t1  Host: predice la orientación a "t0 + horizonte" y la publica en IPC (con t0 y t_objetivo)
t2  Driver: TrackedDevicePoseUpdated(pose predicha, velocidad angular 0)  → SteamVR
t3  Juego: WaitGetPoses() obtiene esa pose → renderiza ojo izq. y der. → Submit
t4  Compositor → driver: SubmitLayer(ojo L/R, mHmdPose) ; Present(sync)
      driver: busca en el historial la pose más parecida a mHmdPose → recupera t0 y t_objetivo
      driver: compone SBS en la ranura k (keyed mutex) → publica FrameInfo{k, mHmdPose, t0, t_obj} → evento
t5  Host: abre ranura k → NVENC → bitstream → VIDEO_FRAME{cabecera con mHmdPose, t0, t_obj} ── vídeo ──► teléfono
t6  Teléfono: MediaCodec decodifica → SurfaceTexture
t7  Teléfono, en cada vsync (120 Hz): toma el último frame + orientación actual predicha al instante de fotones
      reproyección: R_delta = R_actual⁻¹ · R_render  → distorsión Cardboard por ojo → swap
      latencia foto-a-fotón = t_display − t0   (mismo reloj: el del teléfono)
```

Detalles:

* **Velocidad angular 0 hacia SteamVR (patrón de ALVR):** si se pasa velocidad, SteamVR extrapola y `mHmdPose`
  deja de coincidir con ninguna muestra conocida. La predicción la hace el host con un horizonte basado en la
  latencia medida (configurable, con tope).
* **Desacople de frecuencias:** el juego/stream va a 60/72/90/120 fps; la pantalla a 60 o 120 Hz. El teléfono
  siempre muestra el frame más reciente, reproyectado a la orientación del momento. Si no llega frame nuevo, se
  reproyecta el anterior (sin congelar la imagen respecto a la cabeza).
* **Sobrebarrido (overscan):** el FOV de render será algo mayor que el FOV visible de la lente para que la
  reproyección no muestre bordes negros en giros rápidos (valor a calibrar en Fase 4).

## 4. Hilos

**Driver (`vrserver.exe`):**

| Hilo | Prioridad | Trabajo |
|---|---|---|
| Hilo de SteamVR (llamadas DirectMode) | de SteamVR | `CreateSwapTextureSet`, `SubmitLayer`, `Present` (composición en GPU), `PostPresent` (espera vsync virtual) |
| Poses | alta | Espera el evento de pose del host → `TrackedDevicePoseUpdated` |
| Vsync virtual | alta | Temporizador a la frecuencia configurada → `VsyncEvent` (si se usa `Prop_DriverDirectModeSendsVsyncEvents_Bool`, validar en Fase 5) |
| `RunFrame` | de SteamVR | Eventos de SteamVR, estado del host |

**Host (`CardboardRacingVR.exe`):**

| Hilo | Prioridad | Trabajo |
|---|---|---|
| UI | normal | ImGui a 60 Hz (se reduce cuando la ventana está minimizada) |
| Sesión/control | normal | TCP de control, descubrimiento UDP, emparejamiento, configuración |
| Tracking | **tiempo crítico** | Recepción, reloj, predicción, escritura en IPC |
| Vídeo | **alta** | Espera FrameInfo → NVENC → empaquetado → envío |
| ADB | baja | `adb devices`, `adb reverse`, vigilancia del cable |
| Telemetría | baja | NVML (temperatura/uso GPU), estadísticas a la UI |

**Teléfono:**

| Hilo | Trabajo |
|---|---|
| Sensores (`HandlerThread`, prioridad urgente) | Eventos IMU → fusión → publicación lock-free + envío |
| Red | Sockets de control/tracking/vídeo, reensamblado de fragmentos |
| Decodificador | Callbacks asíncronos de MediaCodec |
| Render (EGL) | Choreographer → reproyección + distorsión → `eglSwapBuffers` |
| UI | Compose/Views para menús y calibración (fuera del bucle de render) |

## 5. IPC driver ↔ host (diseño, se implementa en Fase 5)

Objeto de memoria compartida `Local\CardboardRacingVR_IPC_v1` (creado por el host; el driver lo abre) y eventos
`Local\CRVR_PoseEvent`, `Local\CRVR_FrameEvent`.

| Bloque | Contenido |
|---|---|
| Cabecera | magic, versión, PID host, PID driver, estado (host vivo, teléfono conectado, streaming) |
| Configuración (host → driver) | ancho/alto por ojo, fps, tangentes de FOV por ojo, IPD, segundos vsync→fotones |
| Pose (host → driver) | *seqlock*: cuaternión predicho, t_muestra, t_objetivo, flags |
| Historial (driver) | últimas ~360 poses enviadas (para casar `mHmdPose`) |
| Ranuras de frame ×3 (driver → host) | handle compartido de textura SBS, índice, `mHmdPose`, t_muestra, t_objetivo, QPC de Present |

Texturas de stream: las crea el **driver** en el adaptador del compositor, con keyed mutex (clave 0 = escribe el
driver, clave 1 = lee el host). Si el host no puede abrirlas (adaptador distinto, riesgo R1), lo reporta en la UI.

## 6. Sistemas de coordenadas (validar en Fase 2)

* **OpenVR:** dextrógiro, +X derecha, +Y arriba, −Z adelante (cabeza mirando a −Z).
* **Android (mundo de `GAME_ROTATION_VECTOR`):** +Z hacia arriba (gravedad), X/Y horizontales (yaw arbitrario).
  Conversión mundo Android → mundo OpenVR: `(x, y, z) → (x, z, −y)` (rotación −90° en X).
* **Dispositivo → cabeza**, teléfono apaisado con la pantalla hacia los ojos y la parte superior del teléfono a
  la izquierda (`Surface.ROTATION_90`): `X_cabeza = −Y_disp`, `Y_cabeza = X_disp`, `Z_cabeza = Z_disp`
  (comprobado que es dextrógiro). Para `ROTATION_270` se invierten X e Y.
* El teléfono envía la orientación **ya convertida a convención OpenVR y recentrada**; el PC no conoce detalles
  de Android.
* **Reloj del teléfono** en el protocolo: `System.nanoTime()` (`CLOCK_MONOTONIC`). Los timestamps de
  `SensorEvent` (base `elapsedRealtimeNanos`) se convierten con el desfase medido al arrancar.

## 7. Decisiones de arquitectura (ADR)

| ID | Decisión | Alternativas descartadas | Motivo |
|---|---|---|---|
| ADR-01 | HMD como **driver OpenVR** | Runtime OpenXR | AC y ACC hablan OpenVR; un runtime OpenXR es mucho más grande y necesitaría OpenComposite |
| ADR-02 | **Implementación propia**, ALVR como referencia (MIT) | Fork ALVR, PhoneVR | Alcance más estrecho; PhoneVR es GPL-3 y está desactualizado |
| ADR-03 | **`IVRDriverDirectModeComponent`** | `IVRVirtualDisplay`, captura de escritorio | Texturas por ojo + pose por capa; sin copia a CPU |
| ADR-04 | **Host separado del driver** (IPC + texturas compartidas) | Todo dentro del driver | Robustez, pruebas sin SteamVR |
| ADR-05 | Windows en **C++20 + CMake + MSVC + Dear ImGui (D3D11)** | C#/WPF + C++ | Un solo lenguaje y un solo dispositivo D3D11 para UI, vista previa y NVENC; sin runtime .NET |
| ADR-06 | Android en **Kotlin + OpenGL ES 3.0** | Vulkan, NDK | MediaCodec → SurfaceTexture → textura OES es el camino más directo; dos mallas por frame no justifican Vulkan |
| ADR-07 | **Distorsión y reproyección en el teléfono** | Distorsión en el PC | El teléfono tiene la orientación más reciente y la óptica; compensa la latencia de red |
| ADR-08 | Teléfono = cliente. USB: **adb reverse (TCP)**. Wi-Fi: **TCP control + UDP tracking + UDP vídeo** | Un solo canal multiplexado | Evita bloqueo de cabeza de línea entre vídeo y tracking |
| ADR-09 | **HEVC** por defecto, H.264 de respaldo, AV1 a evaluar | — | Mejor calidad por bit; ambos lados tienen hardware |
| ADR-10 | **3DoF real**; posición fija; modelo de cuello opcional y apagado por defecto | Simular 6DoF | El hardware no mide posición |
| ADR-11 | Predicción en el host, poses a SteamVR **sin velocidad** | Dejar que SteamVR extrapole | `mHmdPose` casa exactamente con una muestra conocida |

## 8. Identidad visual compartida (ambas apps)

* Fondo `#0E1013`, superficies `#171A1F`, bordes `#262A31`, texto `#E6E8EB`, secundario `#8A919C`.
* Acento "telemetría" `#2EE6A6` (estado OK), aviso `#FFB547`, error `#FF5C5C`.
* Tipografía: Inter (UI) y JetBrains Mono (cifras/telemetría), ambas con licencia OFL.
* Sin publicidad, sin cuentas, sin servicios en la nube. Todo local.
