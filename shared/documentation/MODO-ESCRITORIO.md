# Modo escritorio — la pantalla del PC en el visor

Fecha: 2026-11-30 (pantalla fija delante: 2026-12-15) · Estado: **funcional**, probado por USB con el teléfono (sin el
visor puesto). La pantalla fija delante está probada en el emulador de Android; falta probarla en el S24.

La pantalla del portátil aparece en el visor como una pantalla virtual grande y algo curva. El ratón se mueve con la
cabeza: el cursor está siempre en el centro de tu vista. No hace falta SteamVR.

Arriba de la tarjeta **"Escritorio en el visor"** eliges dónde se ve la pantalla:

| Opción | Qué ves | Ratón |
|---|---|---|
| Fija en la habitación | La pantalla queda quieta en el espacio y la recorres girando la cabeza | Por cabeza (o el tuyo) |
| Fija delante (visor de dron) | La pantalla va pegada a la vista, como en unas gafas FPV: no se mueve aunque gires la cabeza | El tuyo |
| Realidad aumentada | La pantalla flota en tu habitación, sobre la cámara del teléfono | Por cabeza (o el tuyo) |

Cambiar de opción reinicia el stream si está activo.

## Uso

1. App del PC, tarjeta "Vídeo": fuente **"Escritorio del PC"**, resolución y fps. Pulsa "Enviar el escritorio al
   teléfono".
2. Mira al frente y pulsa **Ctrl+Alt+C** (o el botón de recentrado del volante). La pantalla se coloca delante y el
   cursor va al centro.
3. Mueve la cabeza para mover el cursor. Los clics y el teclado, con tu ratón, touchpad y teclado.
4. **Ctrl+Alt+M** activa o desactiva el ratón por cabeza, para volver a usar el touchpad. Con el ratón por cabeza
   desactivado, la pantalla queda fija y el cursor real se dibuja donde esté.

Ajustes en la tarjeta **"Escritorio en el visor"**. Se aplican en directo y se guardan en `settings.ini`
(`desktop.*`):

| Ajuste | Qué hace | Por defecto |
|---|---|---|
| Tamaño | Ángulo horizontal que ocupa la pantalla vista de frente (40–140°) | 100° |
| Curvatura | 0 % plana · 100 % cilindro centrado en tus ojos. La anchura se conserva, así que curvar acerca los bordes | 25 % |
| Distancia | Profundidad estéreo de la pantalla (0,6–4 m) | 1,5 m |
| Ganancia (izq., der., arriba, abajo) | Cuánto se mueve el cursor por grado de cabeza. ×1 = la pantalla queda fija en el espacio | ×1 |
| Límite (izq., der., arriba, abajo) | Giro de cabeza a partir del cual el cursor se detiene (0–90°) | 60° / 60° / 45° / 45° |

La pantalla fija delante guarda su propio tamaño, curvatura y distancia (`desktop.fixed*`, por defecto 70°, 0 % y 2 m).
Así, cambiar de opción no estropea la pantalla de la habitación. La opción elegida se guarda en `desktop.mode`
(0 habitación, 1 fija delante, 2 realidad aumentada).

## Cómo funciona

* **Captura**: DXGI Desktop Duplication del monitor principal, en la GPU NVIDIA (la que controla la pantalla del
  portátil y codifica con NVENC). Sin copias a la CPU ni entre GPUs. Si el escritorio no cambia, se reutiliza el último
  frame. Si Windows corta la captura (UAC, pantalla de bloqueo, cambio de modo), se reintenta cada 500 ms.
* **Render** (`desktop_view.cpp`): un rayo por píxel desde cada ojo (IPD 63 mm) corta el tramo de cilindro o el plano y
  muestrea el escritorio. El cursor es una flecha blanca con borde negro dibujada en su punto. Después se codifica con
  NVENC y el teléfono aplica las lentes y la reproyección, igual que con el patrón de prueba.
* **Ratón** (`desktop_math.h`, probado en `test_desktop.cpp`):
  - con la cabeza en (yaw, pitch) respecto a la referencia, el ángulo del cursor sobre la pantalla es
    `clamp(ganancia × clamp(ángulo, ±límite), bordes)`, con ganancia y límite propios de cada lado;
  - ese ángulo se convierte en un píxel del escritorio y se aplica con `SetCursorPos` en píxeles físicos, con cada
    muestra del teléfono (~200 Hz);
  - la pantalla se gira lo justo para que ese punto quede en el centro de la vista.
  Con ganancia ×1 y dentro de límites la pantalla no se mueve. Con más ganancia se desplaza un poco con la cabeza.
  Pasado el límite o el borde, acompaña a la cabeza.
* **Referencia**: al centrar se toman solo el yaw y el pitch de la cabeza (sin alabeo), para que la pantalla no salga
  torcida. Si el teléfono se recentra por su cuenta, la pantalla se recentra con él (flag `kTrackingRecentered` de la
  muestra).

## Medido (USB, 2560×1440 @ 72, HEVC 30 Mbps)

* PC: 72 fps; render + codificación 2,2 ms (p95 3,0).
* Teléfono: 72 fps, 0 descartados; del inicio del frame en el PC a la pantalla 9,2 ms; de la pose a la pantalla 17,8 ms
  (p95 21,1).
* Ratón por cabeza: el cursor de Windows siguió al teléfono (verificado leyendo `GetCursorPos` durante la prueba).
  En la captura del teléfono la flecha queda en el centro de la vista.
* Captura: `tests/measurements/capturas/escritorio-telefono.png`.

## Pantalla fija delante (visor de dron)

Opción **"Fija delante (visor de dron)"** en la tarjeta "Escritorio en el visor". La pantalla queda siempre en el mismo
sitio delante de tus ojos, gires o muevas la cabeza, como la imagen de unas gafas FPV. Sirve para ver vídeo o una
emisora de dron, o para leer sin buscar la pantalla con la cabeza.

* **Ajustes.** Tamaño, curvatura y distancia, en directo, igual que en la habitación. La distancia solo cambia la
  profundidad estéreo; el tamaño es el ángulo que ocupa.
* **Que se vea entera.** Lo que queda fuera de las lentes no se puede mirar, porque la cabeza no mueve la pantalla.
  Con el teléfono conectado, la tarjeta calcula con el campo de visión del visor el tamaño máximo con el que se ven las
  cuatro esquinas con los dos ojos ("Se ve entera en tu visor (cabe hasta unos N°)"). Si te pasas, avisa y el botón
  **Ajustar** pone ese tamaño. La curvatura abre los bordes hacia los lados, así que con la pantalla curva cabe menos
  ancho. Con un visor de 45° hacia la nariz, a 2 m: 89° plana y unos 76° con curvatura 100 % (`test_desktop.cpp`).
* **Ratón.** No hay ratón por cabeza: se usa el tuyo y se dibuja el cursor real. Ctrl+Alt+M y Ctrl+Alt+C no hacen nada.
  Tampoco hace falta centrar.

**Cómo funciona**

* **PC.** Igual que en realidad aumentada: envía el escritorio plano a su resolución física, con el cursor dibujado
  (`STREAM_CONFIG.layout = 2`, PROTOCOL.md). La geometría va en el `STREAM_CONFIG` y los cambios en vivo por `SET_PARAM`
  `desktop.widthDeg`, `desktop.curvature` y `desktop.distance`.
* **Teléfono.** Usa el mismo trazado de rayos por ojo que la realidad aumentada, pero con la cabeza siempre en la
  referencia: sin giro, sin posición y sin cámara (fondo oscuro). Los ojos quedan a ±IPD/2, así que la pantalla tiene
  estéreo. No hay reproyección: no hay nada que compensar, así que tampoco hay temblor. La cámara no se abre y la
  pantalla del teléfono se queda en su frecuencia normal (120 Hz en el S24).

## Realidad aumentada: la pantalla flotando en tu habitación

Opción **"Realidad aumentada"** en la tarjeta "Escritorio en el visor" (reinicia el stream si está activo).

**Por qué el Galaxy S24 y no el iPhone 14 Pro Max.** El iPhone tiene mejor hardware de RA (LiDAR, ARKit), pero:
* hacer una app de iOS exige un Mac con Xcode y firmarla con una cuenta de Apple (con la gratuita caduca a los 7 días);
* todo el sistema ya está en el S24: vídeo, decodificador, lentes Cardboard, tracking y protocolo;
* el S24 tiene ARCore (Google Play Services para RA 1.57 ya instalado), que da la imagen de la cámara y seguimiento
  **6DoF**.

**Cómo funciona**

* **PC.** Envía el escritorio **plano**, a su resolución física (1920×1200 aquí) y con el cursor dibujado. No hay
  render estéreo en el PC (`STREAM_CONFIG.layout = 1`, PROTOCOL.md). El ratón por cabeza sigue igual.
* **Teléfono, por cada refresco y por ojo:**
  * el fondo es la última imagen de la cámara trasera (ARCore), colocada con su propia pose: queda quieta en la
    habitación aunque llegue con ~30 ms de retraso;
  * encima va la pantalla (tamaño, curvatura y distancia del PC), trazando un rayo desde la posición real de cada ojo.
    Se ve en estéreo y no se mueve si te acercas, te inclinas o te desplazas: ARCore da la posición, no solo el giro;
  * la vista usa el giroscopio a ~200 Hz con predicción, igual que en VR, así que no hereda la latencia de la cámara.
* **Alineación.** ARCore y el giroscopio tienen "mundos" distintos. La rotación entre ambos se estima comparando la
  cabeza en los dos solo cuando está casi quieta, y se adopta al instante tras un recentrado (`ArMath.Alignment`).
* **Centrar** (botón, volante o Ctrl+Alt+C) pide el recentrado al teléfono. Así la pantalla que dibuja él y la
  referencia del ratón del PC cambian con la misma muestra.
* ARCore corre en su propio hilo con un contexto GL compartido. Dentro del render, su `update()` (3–8 ms) bajaba la
  pantalla de 117 a ~55 Hz.

**Medido (USB, escritorio 1920×1200 a 60 fps, HEVC 40 Mbps)**

| | Valor |
|---|---|
| Cámara | 1920×1080 a 30 fps (el S24 no ofrece 60 en ARCore) |
| Seguimiento | 6DoF activo |
| Render del teléfono | p95 1,6–3,5 ms |
| Pantalla del teléfono | **60 Hz** con la cámara abierta: Samsung la limita y pedir el modo de 120 Hz no lo cambia. Vuelve a 120 Hz al cerrar la RA. |
| Tracking → presentación | 29 / 32 ms (media / p95) |
| PC → presentación | 43 / 52 ms |

Capturas: `tests/measurements/capturas/ra-escritorio-telefono.png` (pantalla de 100°) y `ra-camara-telefono.png`
(pantalla de 30°, con la cocina detrás). Registros en `tests/measurements/ra/`.

**Cámaras del fondo (2026-12-21)**

Selector **"Cámaras del teléfono"** en la tarjeta "Escritorio en el visor" (`desktop.arCameras`, `SET_PARAM ar.cameras`). Se
puede cambiar en marcha: el teléfono reabre la cámara en 1–3 s.

| Modo | Campo del fondo | Movimiento | Fondo | GPU del teléfono |
|---|---|---|---|---|
| Las dos a la vez (por defecto) | 101° | 6DoF | 30 fps, con relieve | ~46–54 % |
| Solo la principal | 73° | 6DoF | 30 fps | ~19 % |
| Solo la ultra | 101° | solo giro (3DoF) | 60 fps | ~14 % |

* **Las dos.** ARCore sigue solo con la principal; la ultra se dibuja alrededor. Cómo se abren y se casan:
  CAMARAS-SIMULTANEAS.md. Relieve: PROFUNDIDAD-RA.md. El fondo sale una imagen más tarde (~33 ms) que con una sola cámara,
  porque se espera a que las dos enseñen el mismo instante. Si la ultra falla o pasan 4 s sin imágenes, sigue solo con la
  principal.
* **Solo la ultra** (`WideCamera.kt`). Sin ARCore: cada imagen se coloca con la orientación del giroscopio en el instante en que
  se tomó (`PoseHistory`). Al desplazarte, la pantalla se mueve contigo. Si no se puede abrir, usa el modo de la principal
  y lo dice en la línea de estado.
* El estado (fps, seguimiento, relieve) sale en esa misma tarjeta (`stats.ar`), no sobre la imagen del visor.
* **Medido en el S24 (USB, 1920×1080 a 60 fps):** render p95 1,4–2,5 ms y tracking → presentación 28 / 31 ms en los tres modos.
  Hasta siete cambios seguidos y salir y volver a la app: sin caídas.
* ARCore no admite dos sesiones a la vez: se cae. Por eso todo lo que abre y cierra cámaras va en un solo hilo
  (`UltraWide.ctl`) y la sesión se crea cuando la anterior ya está cerrada.
* Sin comprobar: los tres modos con el visor puesto y la cabeza en movimiento, y el calor en sesiones largas.

**Requisitos y límites de la RA**

* Permiso de cámara. Se pide al empezar; en esta prueba lo concedí por adb.
* **El visor no debe tapar la cámara trasera.** Muchos Cardboard tapan esa esquina: hay que recortar el cartón o usar
  un visor con hueco.
* La cámara principal cubre unos 73° de ancho. Sin la ultra gran angular, lo de alrededor queda oscuro.
* Sin relieve, el fondo es mono: la habitación no tiene profundidad estéreo. La pantalla sí la tiene.
* La alineación supone sensibilidad ×1 y sin inversión en los ajustes de tracking (los valores por defecto).

## Limitaciones

1. **Legibilidad**: 1920 píxeles de escritorio repartidos en ~100° y vistos con lentes Cardboard. El texto pequeño se
   lee mal. Mejora con 3840×2160, menos tamaño o más zoom en Windows.
2. **Probado sin el visor puesto**, con el teléfono en la mesa o en la mano. Falta tu prueba de comodidad.
3. **Pantalla controlada por la GPU integrada** (modo híbrido u Optimus): la captura entre GPUs no está implementada y
   el modo da un error claro. En este portátil la pantalla la controla la NVIDIA.
4. **Solo el monitor principal.**
5. **`crvr_probe` por Wi-Fi no conecta**: la regla del cortafuegos de Windows (perfil Público) solo permite
   `CardboardRacingVR.exe`. Con la app del PC no hay problema. No he cambiado el cortafuegos.
6. La reproyección del teléfono supone contenido fijo en el mundo. Con ganancia distinta de ×1, o pasado el límite,
   la pantalla se mueve con la cabeza y puede notarse un pequeño temblor en movimientos rápidos. Con la pantalla fija
   delante no hay reproyección ni temblor.

## Sin interfaz

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --desktop --video 2560x1440@72 --bitrate 30000 --seconds 120
```

Opciones: `--no-head-mouse`, `--curvature 0.25`, `--screen-deg 100`, `--distance 1.5`.

Realidad aumentada y pantalla fija delante (la resolución debe ser la del escritorio):

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --ar --video 1920x1200@60 --seconds 120
```

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --fixed --video 1920x1200@60 --seconds 120
```

Con `--fixed`, sin `--screen-deg`, `--curvature` ni `--distance`, la pantalla es la de por defecto de ese modo (70°,
plana, 2 m).
