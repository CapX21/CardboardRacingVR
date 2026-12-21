# 05 · Guía de configuración de simuladores (BORRADOR)

> Borrador basado en documentación de la comunidad. La sección de Assetto Corsa ya está verificada (Fase 6);
> ACC se verificará en la Fase 7.

## Común a ambos juegos

1. Cardboard Racing VR PC conectado al teléfono (USB recomendado) y el driver `cardboardracing` como único HMD
   activo en SteamVR.
2. SteamVR → Ajustes → Vídeo: resolución **100 %** (desactivar la escala manual del 300 % que hay ahora).
   La resolución real se elige con el perfil de Cardboard Racing VR.
3. Recentrar con el volante quieto mirando al frente (botón del teléfono, tecla del PC o botón del volante asignado
   en la app del PC).
4. Ajustar el asiento dentro del juego: sin la cámara (paso 6), la posición de la cabeza no se mueve con tu cuerpo.
5. Calibrar el visor una vez con el **Asistente de calibración** (app del PC → tarjeta "Visor"). Son seis pasos, y en
   cada uno el teléfono muestra un patrón distinto:
   * lentes: una cruz verde y otra roja que deben verse como una sola;
   * altura: anillos y horizonte;
   * distorsión: una rejilla con rectas;
   * escala: una rejilla fija en la habitación;
   * tu IPD: se aplica a SteamVR en caliente;
   * guardar: el resultado como **preset con nombre**, por ejemplo "con gafas" y "sin gafas".
   Con el visor puesto se ajusta con el teclado: ← → cambian el valor (con Mayús, ×4), ↑ ↓ eligen el ajuste, Intro
   pasa al siguiente paso y Retroceso vuelve. Los presets se guardan en `%LOCALAPPDATA%\CardboardRacingVR\settings.ini`.
6. **Posición de la cabeza con la cámara (opcional):** inclinarte para ver el vértice, asomarte al retrovisor o
   acercarte al tablero mueve la vista, no solo girarla.
   1. Abre **Seguimiento de manos** (o **VR con manos (abrir todo)**). En "Qué seguir" deja marcada solo **Cabeza**: al
      volante las manos no hacen falta.
   2. La cámara del notebook debe estar delante de ti y ver tu cabeza y tus hombros.
   3. Siéntate en tu postura de conducir y **recentra** (botón del volante, del teléfono o de la app del PC). El
      recentrado también pone a cero la posición.
   4. Si al inclinarte la vista se mueve de más o de menos, ajusta **Movimiento**. Si el problema es al acercarte a la
      cámara, ajusta **Profundidad**.
   La orientación sigue viniendo del teléfono. La cámara solo añade el desplazamiento, con unos 0,1 s de retraso (va a
   20–30 fps), así que es para inclinarte, no para movimientos bruscos. Detalles en `windows/hand-tracking/LEEME.md`.

## Assetto Corsa (prioridad 1)

Soporte: **OpenVR nativo** (y Oculus SDK, que no usaremos).

**Verificado en la Fase 6** (ver [informe](FASE-6-informe.md)):

* **Modo OpenVR:**
  * lanzador oficial: opciones de vídeo, modo de cámara OpenVR (queda `[CAMERA] MODE=OPENVR` en
    `Documents\Assetto Corsa\cfg\video.ini`);
  * o Content Manager: Ajustes → Assetto Corsa → Vídeo → **Rendering mode = OpenVR**;
  * `acs.exe` arranca directamente desde su carpeta con el último `race.ini` solo con la variable
    `SteamAppId=244210` y el mismo nivel de permisos que Steam. Con Steam abierto como administrador (así está ahora)
    falla con "Steam init failed": hay que abrir AC desde Steam o desde su lanzador.
* **Recentrar:** con el botón del volante asignado en la app del PC (tarjeta "Orientación de la cabeza"). AC también
  tiene su "Reset camera in VR" en Controles → Sistema; con el nuestro no hace falta.
* **Altura y posición del asiento:** Ctrl + flechas dentro de AC. Sin la cámara (paso 6 de "Común") la cabeza no se
  mueve con tu cuerpo.
* **Rendimiento** con RTX 5070 Laptop y los gráficos actuales, parado en boxes:
  * 72 fps en 1440p (GPU 6,4 ms p95) y en 4K (9,2 ms);
  * 90 fps en 1080p (4,6 ms);
  * sin reproyección.
  Falta medir en carrera. Para hacerlo, abre **Medir rendimiento VR** (escritorio, `tools/medir-rendimiento-juego.cmd`)
  y después entra a pista con coches de la IA. Espera a SteamVR y al juego, ignora SteamVR Home, mide 2 minutos tras
  20 s de margen y guarda el resultado en `tests/measurements/`. Si SteamVR se abrió como administrador y no mide,
  ábrelo con clic derecho → Ejecutar como administrador.
* **Escala:** AC recibe IPD 63 mm y el FOV del perfil del visor. Si la cabina parece grande o pequeña, ajusta el IPD.
* Custom Shader Patch (CSP) instalado y compatible. Desactiva por sí mismo "Extra FX" en VR.

## Assetto Corsa Competizione (prioridad 2, no instalado)

Soporte: Unreal Engine 4 con el plugin **SteamVR/OpenVR** (la propia instalación incluye
`Engine\Binaries\ThirdParty\OpenVR\OpenVRv1_5_17`). OpenXR solo es posible con capas de traducción
(OpenComposite); no lo necesitamos porque nuestro visor es un HMD de SteamVR.

* Lanzar el juego en modo SteamVR desde Steam (opción de lanzamiento; se verificará en Fase 7).
* Es notablemente más pesado en VR: se esperan ajustes de calidad bajos/medios y, posiblemente, 72 fps en lugar
  de 90 con 8 GB de VRAM.
* Ajustes avanzados habituales de la comunidad en `engine.ini` (antialiasing temporal, LOD, streaming de
  texturas): se evaluarán con mediciones en Fase 7, no se aplican a ciegas.

## Minecraft Java VR (CurseForge + Vivecraft) — preparado, pendiente de probar

El modo VR lo da el mod **Vivecraft** (Forge, NeoForge y Fabric; 1.21.1 y 26.1.x entre otras). Vivecraft abre
SteamVR por OpenVR, y su modo OpenXR también acaba en SteamVR. En este PC, `openvrpaths.vrpath` y el runtime activo
de OpenXR (`steamxr_win64.json`) apuntan a SteamVR, así que ve nuestro visor como un juego de Steam. No hacen falta
cambios en el driver.

1. En CurseForge (con tu cuenta oficial de Minecraft): **crea un perfil nuevo** y limpio, por ejemplo
   **1.21.1 + NeoForge**, y añade el mod **Vivecraft**. Fichero actual: `vivecraft-1.21.1-1.3.15-neoforge.jar`,
   5,7 MB, sin dependencias. Mejor no mezclarlo con modpacks grandes.
2. App del PC: tarjeta "Vídeo" en modo SteamVR → "Iniciar SteamVR" → "Enviar SteamVR al teléfono".
3. "Minecraft VR: abrir CurseForge" (tarjeta "Simuladores") → Jugar en el perfil con Vivecraft.
4. **Sin mandos, usa el modo sentado** de Vivecraft (ajustes VR → modo sentado): teclado y ratón como siempre, y la
   cabeza solo mira.

La tarjeta "Simuladores" lista las instancias de CurseForge que ya tienen Vivecraft.

## Vídeos VR y webs WebXR en Chrome (verificado)

Chrome (158) usa WebXR con el runtime OpenXR activo, que es SteamVR. Así que ve nuestro visor como cualquier visor de
PC, sin extensiones ni ajustes.

**Por qué a veces "no lo reconocía".** Una web que pide VR hace que SteamVR arranque solo. Si la app del PC no estaba
abierta, el driver no encontraba el host y SteamVR se quedaba sin visor ("HmdNotFound") hasta reiniciarlo. Ahora:

1. Si SteamVR arranca antes que la app, el driver la abre minimizada (con `--steamvr`, usando la ruta que la app deja
   en `%LOCALAPPDATA%\CardboardRacingVR\host-path.txt`) y espera hasta 20 s a que publique la configuración.
2. Abierta así, la app usa SteamVR como fuente en esa sesión (aunque la guardada sea el escritorio).
3. En modo SteamVR el vídeo al teléfono arranca solo cuando el driver está cargado y el teléfono conectado. Si pulsas
   "Detener vídeo", no vuelve a arrancar solo hasta que pulses "Enviar".
4. La lógica de la app (este arranque, la configuración del driver y el botón del volante) sigue funcionando con la
   ventana minimizada. Antes se paraba.

**Prueba (2026-12-01)**, con la página `tools/webxr-test/index.html` servida en localhost y un Chrome con perfil
temporal:
* SteamVR abierto primero, con la app cerrada: el driver abrió la app en 0,3 s; el HMD quedó activo a 1920×2160 por
  ojo y 120 Hz; el vídeo empezó 0,5 s después.
* `isSessionSupported('immersive-vr') = true`; la sesión se abrió con 2 vistas y un framebuffer de 5424×3052, a
  116 fps.
* El teléfono mostró el color de la página a 120 Hz (`tests/measurements/capturas/webxr-chrome-telefono.png`).

**Si una web sigue sin entrar en VR:**
* La primera vez Chrome pide permiso para "usar tus dispositivos de realidad virtual". Si lo rechazaste, permítelo en
  el icono a la izquierda de la dirección → Configuración del sitio.
* Algunas webs usan todavía WebVR, la API antigua que Chrome eliminó, o piden funciones que Chrome de escritorio no
  tiene (capas WebXR). Eso no depende del visor.
* YouTube en el PC no ofrece ver en visor (le pasa a cualquier visor de PC). Para eso está la extensión
  [`windows/chrome-extension`](../../windows/chrome-extension/LEEME.md) «Ver en el visor». Pone un botón sobre cualquier
  vídeo y lo dibuja con WebXR en 360° (incluido el cubo EAC 3×2 con el que YouTube sirve el 360 en el PC), 360° 3D,
  180° 3D o pantalla de cine.
  * Verificado: el botón aparece en youtube.com y la proyección EAC reconstruye un panorama continuo, sin cortes entre
    caras (`tests/measurements/capturas/youtube-eac-a-panorama.png`).
  * Pendiente: tu prueba con el visor puesto. Chrome solo acepta el clic que abre la sesión VR con la ventana visible y
    en primer plano, así que no pude simularlo con la ventana de pruebas minimizada.

## Lanzadores desde la app del PC (previsto)

| Botón | Acción |
|---|---|
| Iniciar SteamVR | `steam://rungameid/250820` |
| Iniciar Assetto Corsa | Content Manager si está instalado; si no, `steam://rungameid/244210` |
| Iniciar ACC | `steam://rungameid/805550` |
