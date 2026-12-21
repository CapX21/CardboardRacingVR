# Informe de la Fase 5 — Driver de SteamVR

Fecha: 2026-11-30 · Estado: **funcional de punta a punta (hito H4)**. SteamVR reconoce "Cardboard Racing VR" como visor.
Una aplicación VR real recibe las poses del teléfono, y sus frames llegan al teléfono con distorsión de lentes a 72 fps
sin pérdidas.

Queda pendiente:
* el dashboard de SteamVR que se abre al arrancar (ver §4);
* probarlo con un juego (Fase 6).

## 1. Qué funciona

* **`driver_cardboardracing.dll`** (OpenVR 2.15.6, `IServerTrackedDeviceProvider` + HMD con `IVRDisplayComponent` y
  `IVRDriverDirectModeComponent_009`):
  * el HMD toma su configuración del host: resolución por ojo, fps, FOV del visor con un 10 % de margen, IPD y LUID
    de la GPU NVIDIA;
  * las poses del teléfono se entregan con `TrackedDevicePoseUpdated` en cuanto llegan, a 200–477 Hz, con velocidad
    angular 0 para que SteamVR no extrapole;
  * DirectMode:
    - las texturas de las capas se crean en la GPU NVIDIA y se comparten con el compositor de SteamVR;
    - en cada `Present` se espera el keyed mutex de sincronización;
    - las capas se componen en una textura SBS, respetando sRGB/UNORM y mezclando por alfa;
    - se publica en una de 3 ranuras de memoria compartida, con la orientación con la que se renderizó;
  * vsync virtual con `VsyncEvent`; `ShouldBlockStandbyMode` evita que SteamVR apague la "pantalla" cuando el teléfono
    está quieto.
* **IPC host ↔ driver** (`windows/common/include/crvr/common/ipc.h`):
  * memoria compartida `Local\CardboardRacingVR_IPC_v1` con seqlocks, eventos de pose y de frame, y latidos;
  * las texturas pasan sin copias a la CPU (handles de textura compartida con keyed mutex).
* **Host** (app de escritorio y `crvr_probe --steamvr`):
  * publica la configuración y cada pose;
  * el hilo de vídeo toma el frame más reciente del driver, lo copia en la GPU y lo codifica con NVENC. La cabecera
    lleva la orientación de render, para la reproyección del teléfono, y la muestra de tracking que la originó.
* **App de escritorio**:
  * en la tarjeta de vídeo eliges "SteamVR (juegos)" o "Patrón de prueba";
  * muestra el estado del driver (activo, frames, poses).
* **`crvr_vrtest`**: aplicación VR mínima, equivalente a `hellovr`. Usa el `openvr_api.dll` de la propia instalación de
  SteamVR, que no se redistribuye. Dibuja el patrón estéreo con la pose y la proyección de SteamVR y hace
  `Submit` como un juego.
* **`tools/steamvr-setup.ps1`** (con `-Restore` para deshacer):
  * copia de seguridad de `steamvr.vrsettings`;
  * registro del driver;
  * PhoneVR, VRidge e iVRy desactivados, `forcedDriver = cardboardracing` y supersampling manual al 100 %.

Captura real del teléfono con la app VR pasando por SteamVR:
`tests/measurements/capturas/2026-11-30-fase5-steamvr-en-telefono.png`.

## 2. Mediciones (S24, 2560×1440 @ 72 HEVC 40 Mbps, USB, app `crvr_vrtest` durante 150 s)

| Tramo | Resultado |
|---|---|
| Aplicación → SteamVR | 10.800 frames a 72,0 fps, **0 errores de Submit** |
| Driver | 12.434 `Present`, 38.235 poses entregadas a SteamVR |
| PC: copia + NVENC por frame | media 2,7 ms (p95 5,4) |
| Canal de vídeo | 12.426 frames, 249 MB, **0 fallos**, 0 peticiones de IDR |
| Teléfono: frames mostrados | 71–72 fps, **0 descartados** |
| Present en el driver → recibido en el teléfono | 4,3 ms (p95 6,9) |
| Decodificación | 4,5 ms (p95 5,4) |
| **Muestra de tracking usada por SteamVR → frame entregado en el teléfono** | **18,3 ms (p95 22,4)** |
| Present en el driver → presentación prevista en el visor | 29 ms (p95 32–34) |
| Tracking del teléfono → presentación prevista (con reproyección) | 19,5 ms (p95 21,7) |

Datos: `tests/measurements/2026-11-30-steamvr-vrtest-150s.txt`.

## 3. Pruebas automáticas

* C++: **18 casos, 723 comprobaciones, 0 fallos**. Lo nuevo es el IPC:
  * el driver abre la memoria que crea el host;
  * lee la configuración;
  * con escritor y lector concurrentes, ninguna pose sale a medias;
  * llega el evento de pose;
  * el estado del driver se detecta.
* Kotlin: 29 pruebas (protocolo 10, tracking 11, visor 8).

## 4. Problemas conocidos

1. **Dashboard de SteamVR (resuelto).** SteamVR lo abre al arrancar y, mientras está abierto, oscurece la escena al
   ~57 % y pausa la app. Sin mandos no había forma de cerrarlo.
   * `startDashboardFromAppLaunch = false` está aplicado con tu permiso, pero en SteamVR 2.18.4 no basta.
   * **Solución:** el driver añade un mando virtual, sin posición, con rol de mano izquierda y un único botón de
     sistema. Pulsa ese botón una vez 12 s después de arrancar. La app de escritorio tiene "Abrir/cerrar el menú de
     SteamVR", y `crvr_probe` tiene `--system-button-at N`.
   * Medido: dashboard oculto, blanco a 255/255 y la app ya no está en pausa
     (`capturas/2026-11-30-fase5-sin-dashboard.png`).
   * La pulsación manual vuelve a abrirlo, como un botón de sistema real.
   * Efecto secundario: SteamVR ve un "mando izquierdo" que no tiene posición.
2. Sin ninguna aplicación VR abierta, SteamVR solo envía una imagen negra o 0 capas y baja a ~10 fps. Es normal; con
   un juego o con `crvr_vrtest`, 72 fps.
3. La configuración del visor virtual (resolución, fps, FOV) se lee al activarse el driver: si la cambias, reinicia
   SteamVR.
4. El host debe estar abierto antes de SteamVR. Si no, el driver no se carga y SteamVR dice que no hay visor.
5. Posición fija (3DoF): sin modelo de cuello todavía.
6. El tracking del teléfono no se había probado con un juego real: hecho en la Fase 6 (allí se corrigieron el chaperone y el standby).

## 5. Uso

1. Teléfono conectado por USB y la app Cardboard Racing VR abierta en el PC.
2. Elige "SteamVR (juegos)", la resolución y los fps en la tarjeta de vídeo.
3. "Iniciar SteamVR". Cuando el driver aparezca activo, pulsa "Enviar SteamVR al teléfono".

Sin interfaz:

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --start-app --steamvr --video 2560x1440@72 --seconds 300
```

```powershell
build\windows\steamvr-driver\Release\crvr_vrtest.exe --seconds 60
```

Para deshacer los cambios de SteamVR:

```powershell
powershell -ExecutionPolicy Bypass -File tools\steamvr-setup.ps1 -Restore
```

## 6. Siguiente: Fase 6 — Assetto Corsa

* Content Manager → modo OpenVR;
* prueba en circuito;
* IPD/escala;
* recentrado con un botón del volante;
* rendimiento real de GPU+NVENC con el juego cargando la GPU.
