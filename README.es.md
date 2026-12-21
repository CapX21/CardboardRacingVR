<p align="center"><img src="docs/images/banner.svg" alt="Cardboard Racing VR" width="100%"></p>

<p align="center"><a href="README.md">English</a> · <b>Español</b></p>

Pon el teléfono en un visor tipo Cardboard y SteamVR lo verá como un casco de realidad virtual. Cardboard Racing VR es un
sistema completo hecho desde cero para simuladores de conducción: un driver de SteamVR, vídeo de baja latencia por USB y una
app de Android que se encarga del seguimiento de la cabeza, la distorsión de las lentes y la reproyección.

![Assetto Corsa en estéreo en un Galaxy S24](docs/images/assetto-corsa.png)
<p align="center"><sub>Captura real del teléfono: Assetto Corsa a través de SteamVR, vídeo 4K a 72 fps.</sub></p>

## Qué hace

- **Juegos de SteamVR en el teléfono**, con un driver OpenVR propio.
- **El escritorio en una pantalla virtual**: fija en la habitación, fija delante de los ojos (como un visor de dron) o flotando en
  tu cuarto en realidad aumentada.
- **Realidad aumentada con dos cámaras a la vez.** ARCore sigue la posición con la principal (6DoF) y la ultra gran angular
  amplía el fondo a 101°. Depth Anything V2 corre en el NPU del teléfono y cada ojo ve la habitación desde su sitio (solo
  Snapdragon 8 Gen 3).
- **Seguimiento de manos y cabeza con la webcam** (MediaPipe, todo en local): la mano hace de mando de SteamVR e inclinarte
  mueve la vista.
- **Calibración de las lentes desde el PC**, con perfiles para cada visor.

## Medido

Galaxy S24 (Snapdragon) por USB y RTX 5070 Laptop:

| | Resultado |
|---|---|
| Assetto Corsa | 90 fps a 1080p, 72 fps a 1440p y 4K, sin reproyección de SteamVR |
| Sensor del teléfono → imagen entregada a la pantalla | 15–21 ms de media, con el render del juego incluido |
| Seguimiento de la cabeza | 200 Hz (hasta 477 Hz con la fusión propia) |
| Estabilidad | 1440p a 72 fps durante 30 minutos con 0 imágenes descartadas |

Assetto Corsa se midió con el coche parado en boxes. Cómo se obtuvo cada dato: [informes de fase](shared/documentation).

## Estado

Es un proyecto personal que funciona con mi equipo, no un producto terminado.

- **Probado:** Galaxy S24 (SM-S921U) con Android 16, GPU NVIDIA, Windows 11, cable USB, Assetto Corsa, SteamVR y WebXR en Chrome.
  La mayoría de las pruebas se hicieron con el teléfono en la mesa, con capturas y registros.
- **Sin probar:** otros teléfonos, sesiones largas (comodidad y calor), rendimiento en carrera, Assetto Corsa Competizione, y
  el mando de mano, la posición de la cabeza y la RA con el visor puesto.
- **No compatible:** GPU de AMD o Intel, porque el codificador es NVENC.

Si lo pruebas en otro teléfono, [abre una incidencia](https://github.com/capr21/CardboardRacingVR/issues) con el modelo y lo que
pasó, aunque no haya funcionado.

## Probarlo

Las órdenes para compilar están en el [README en inglés](README.md#try-it). Después:

- **Escritorio:** conecta el teléfono con la depuración USB activada, abre `build\windows\desktop-app\Release\CardboardRacingVR.exe`
  y pulsa "Enviar el escritorio al teléfono". Detalles: [modo escritorio](shared/documentation/MODO-ESCRITORIO.md).
- **SteamVR:** con SteamVR cerrado, ejecuta `tools\steamvr-setup.ps1`. Guarda antes una copia de tus ajustes, pone este visor como
  activo y desactiva los drivers PhoneVR, VRidge e iVRy; con `-Restore` se deshace.
- **Relieve en RA:** el modelo compilado no está en el repositorio. [Cómo generarlo](shared/documentation/PROFUNDIDAD-RA.md).

## Documentación

[Arquitectura](shared/documentation/02-arquitectura.md) ·
[Protocolo](shared/protocols/PROTOCOL.md) ·
[Investigación técnica](shared/documentation/01-investigacion-tecnica.md) ·
[Guía de simuladores](shared/documentation/05-guia-simuladores.md) ·
[Cámaras simultáneas](shared/documentation/CAMARAS-SIMULTANEAS.md)

Hecho por [Fernando Caprile](https://github.com/capr21), con buena parte del código escrita con ayuda de Claude (Anthropic).
Licencia [MIT](LICENSE); lo de terceros conserva la suya: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
