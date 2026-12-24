<p align="center"><img src="docs/images/banner.svg" alt="RealityDesk" width="100%"></p>

<p align="center"><a href="README.md">English</a> · <b>Español</b></p>

**Todo tu PC delante de los ojos, con el teléfono que ya tienes.** Pon un Android en un visor tipo Cardboard y usa el escritorio
de Windows en una pantalla virtual, en tu propia habitación con realidad aumentada, o juega a SteamVR. Una webcam sigue tus
manos, así que puedes mover el mouse, hacer clic y desplazarte con gestos.

RealityDesk empezó como *Cardboard Racing VR*, un visor de SteamVR para simuladores de conducción. Ese mismo sistema de baja latencia
servía igual de bien para el resto del computador, y el proyecto creció hacia el escritorio, la realidad aumentada y el control
con las manos. SteamVR sigue siendo una parte central.

![Assetto Corsa en estéreo en un Galaxy S24](docs/images/assetto-corsa.png)
<p align="center"><sub>Captura real del teléfono: Assetto Corsa a través de SteamVR, vídeo 4K a 72 fps.</sub></p>

## Qué hace

| | |
|---|---|
| **Escritorio virtual** | Tu monitor principal en una pantalla fija en la habitación, fija delante de los ojos (como un visor de dron) o flotando en tu cuarto. Tamaño, curvatura y distancia se ajustan en directo |
| **Realidad aumentada** | ARCore sigue la posición con la cámara principal (6DoF) y la ultra gran angular amplía el fondo a 101°. Hay tres modos de cámara, según prefieras más campo de visión o más seguimiento |
| **Relieve en el teléfono** | Depth Anything V2 corre en el NPU y cada ojo ve la habitación desde su sitio (solo Snapdragon 8 Gen 3) |
| **Control con las manos** | Mueve el mouse de Windows, haz clic, arrastra y desplázate con una mano frente a la webcam. En SteamVR, la mano hace de mando |
| **Control con la cabeza** | Apunta con la cabeza en el escritorio virtual; inclínate para mover la vista en SteamVR |
| **Visor de SteamVR** | Driver OpenVR propio, vídeo NVENC por USB, y corrección de lentes y reproyección en el teléfono |
| **Calibración de lentes** | Guiada desde el PC, con perfiles para cada visor |

El seguimiento de manos y cabeza usa MediaPipe y corre entero en tu PC: el vídeo de la webcam no sale de él.

## Gestos con la mano

| Gesto | Acción |
|---|---|
| Mover la mano abierta | Mueve el cursor |
| Juntar pulgar e índice | Clic; mantener para arrastrar, dos veces para doble clic |
| Juntar pulgar y meñique | Clic derecho |
| Índice y medio juntos, arriba o abajo | Desplazar la página; sepáralos para volver sin moverla |

`Ctrl+Alt+H` lo activa y desactiva desde cualquier programa. El mouse de verdad siempre manda, y el clic se suelta si la cámara
pierde la mano. Corre en el PC para no calentar más el teléfono. Windows no deja controlar así los programas abiertos como
administrador. Instalación y ajustes: [guía del seguimiento de manos](windows/hand-tracking/LEEME.md).

## Medido

Galaxy S24 (Snapdragon) por USB y RTX 5070 Laptop:

| | Resultado |
|---|---|
| Assetto Corsa | 90 fps a 1080p, 72 fps a 1440p y 4K, sin reproyección de SteamVR |
| Sensor del teléfono → imagen entregada a la pantalla | 15–21 ms de media, con el render del juego incluido |
| Seguimiento de la cabeza | 200 Hz (hasta 477 Hz con la fusión propia) |
| Estabilidad | 1440p a 72 fps durante 30 minutos con 0 imágenes descartadas |

La webcam sigue las manos a 20–30 fps según la luz, y el cursor se interpola a 125 Hz.

Assetto Corsa se midió con el coche parado en boxes. Cómo se obtuvo cada dato: [informes de fase](shared/documentation).

## Estado

Es un proyecto personal en desarrollo activo. Funciona con mi equipo y no es un producto terminado.

- **Probado:** Galaxy S24 (SM-S921U) con Android 16, ASUS ROG Strix G16 (Ryzen 9 8940HX, RTX 5070 Laptop, 16 GB), Windows 11, cable USB, Assetto Corsa, SteamVR y WebXR en Chrome.
  Los gestos del mouse se probaron con una mano real y la webcam del portátil, sin el visor puesto.
  La mayoría de las pruebas se hicieron con el teléfono en la mesa, con capturas y registros.
- **Sin probar:** otros teléfonos, sesiones largas (comodidad y calor), rendimiento en carrera, Assetto Corsa Competizione, y
  los gestos del mouse, el mando de mano, la posición de la cabeza y la RA con el visor puesto.
- **No compatible:** GPU de AMD o Intel, porque el codificador es NVENC.

Si lo pruebas en otro teléfono, [abre una incidencia](https://github.com/bycaphub/RealityDesk/issues) con el modelo y lo que
pasó, aunque no haya funcionado.

## Probarlo

Los requisitos y las órdenes para compilar están en el [README en inglés](README.md#try-it). Los programas conservan por dentro
el nombre original, *Cardboard Racing VR*. Después:

- **Escritorio:** conecta el teléfono con la depuración USB activada, abre `build\windows\desktop-app\Release\CardboardRacingVR.exe`
  y pulsa "Enviar el escritorio al teléfono". Detalles: [modo escritorio](shared/documentation/MODO-ESCRITORIO.md).
  **Mejor por cable USB:** el modo Wi-Fi, opcional, no va cifrado. Alguien en la misma red podría ver la imagen de tu PC o cortarla.
  Úsalo solo en una red privada de confianza, nunca en un Wi-Fi público. Por USB la app solo escucha dentro de tu PC.
- **Gestos:** ejecuta una vez `npm ci --prefix windows\hand-tracking`, abre `Iniciar seguimiento de manos.cmd` en esa carpeta,
  permite la cámara y pulsa `Ctrl+Alt+H`. También funcionan sin teléfono.
- **SteamVR:** con SteamVR cerrado, ejecuta `tools\steamvr-setup.ps1`. Guarda antes una copia de tus ajustes, pone este visor como
  activo y desactiva los drivers PhoneVR, VRidge e iVRy; con `-Restore` se deshace.
- **Relieve en RA:** el modelo compilado no está en el repositorio. [Cómo generarlo](shared/documentation/PROFUNDIDAD-RA.md).

## Documentación

[Arquitectura](shared/documentation/02-arquitectura.md) ·
[Protocolo](shared/protocols/PROTOCOL.md) ·
[Investigación técnica](shared/documentation/01-investigacion-tecnica.md) ·
[Guía de simuladores](shared/documentation/05-guia-simuladores.md) ·
[Cámaras simultáneas](shared/documentation/CAMARAS-SIMULTANEAS.md)

Hecho por [Fernando Caprile](https://github.com/bycaphub), con buena parte del código escrita con ayuda de Claude (Anthropic).
Licencia [MIT](LICENSE); lo de terceros conserva la suya: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
