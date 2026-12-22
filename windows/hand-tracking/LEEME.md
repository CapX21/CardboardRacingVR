# Seguimiento de manos y cabeza (app independiente)

Sigue tus manos y la posición de tu cabeza con la cámara del notebook usando **MediaPipe**:

* **Manos** (Hand Landmarker): los 21 puntos de cada mano, la punta del índice y el gesto de pinza (pulgar con índice).
  El driver de SteamVR las convierte en un mando para SteamVR Home, el dashboard y los juegos.
* **Cabeza** (Pose Landmarker): dónde está tu cabeza respecto a la cámara, en metros. El driver lo suma a la pose del
  visor: inclinarte o acercarte mueve la vista (en Assetto Corsa, asomarte al vértice o al retrovisor).

Cómo funciona:

* **100 % local.** El vídeo no sale del navegador. Los modelos (`models/hand_landmarker.task`, 7,8 MB, y
  `models/pose_landmarker_full.task`, 9,4 MB) y el motor WASM (`node_modules/@mediapipe/tasks-vision`) se sirven desde
  esta carpeta, sin pedir nada a Internet.
* **Independiente.** No toca la app del PC. Si no la abres, nada cambia: no aparece el mando y el visor no se desplaza.
* **Solo este PC.** Todo escucha en `127.0.0.1`, nada en la red, y se rechazan las conexiones de otras páginas web.

## Usar

La primera vez, con [Node.js](https://nodejs.org) instalado, ejecuta `npm ci` en esta carpeta.

Doble clic en **Seguimiento de manos** (escritorio) o en `Iniciar seguimiento de manos.cmd`. Se abre una ventana de
Chrome con la cámara. La primera vez, Chrome pide permiso para usarla. Para cerrar la app, cierra la ventana negra del
servidor.

* **Qué seguir:** manos, cabeza o las dos. Conduciendo basta con la cabeza (las manos van en el volante); en SteamVR
  Home, las dos.
* Las manos se dibujan encima de la imagen. El círculo de la punta del índice se pone verde con la pinza. La cabeza se
  marca con una cruz azul y el cuerpo con líneas azules.
* **Corregir espejo** (activado por defecto): x crece hacia **tu** derecha y la imagen se ve como en un espejo.
* **Pinza**: sensibilidad. La pinza se activa cuando la distancia pulgar–índice baja de ese valor (relativo al tamaño de
  la palma, así que no depende de lo lejos que esté la mano). Se suelta al separar los dedos un 50 % más, así que no
  parpadea.
* **Cabeza → Movimiento**: multiplica el desplazamiento lateral y vertical (×1 = el real).
* **Cabeza → Profundidad**: lo mismo para acercarte y alejarte de la cámara. Si se pone a "no", se ignora.
* **Cabeza → Campo cámara**: campo de visión horizontal de la webcam (70° por defecto). Solo influye en la profundidad.
* **Poner a cero**: la posición actual pasa a ser el centro. También se pone a cero al **recentrar** (botón del
  volante, del teléfono o de la app del PC) y al cambiar cualquiera de los ajustes de la cabeza.

Medido en este notebook (ASUS FHD webcam, 1280×720, motor GPU, luz de la habitación):

* 20 fps con manos y cabeza a la vez, lo mismo que solo con manos (limita la cámara, que da hasta 30 fps con buena luz);
* cabeza detectada en el 100 % de los fotogramas, sin visor;
* temblor de la posición de la cabeza, ya filtrada: 0,8 mm lateral, 1,2 mm vertical y 3 mm en profundidad (RMS);
* distancia medida a la cámara: 0,74 m.

**Falta probarlo con el visor puesto.** El centro de la cabeza se calcula con nariz, ojos, orejas y boca para que
funcione aunque el visor tape los ojos.

## Mouse con la mano

Marca **Usar la mano como mouse de Windows** o pulsa **Ctrl+Alt+H** (activa y desactiva, desde cualquier programa). Lo
hace todo el PC con la webcam: el teléfono no trabaja más.

* **Calibrar los gestos:** pide seis gestos y ajusta los límites a tu mano y a tu cámara. Al final dice cuántos de los que
  hiciste habría reconocido. **Valores normales** lo deshace. No guarda vídeo ni la grabación, solo los límites.
* **Mover:** mueve la mano abierta delante de la cámara. El recuadro amarillo equivale a toda la pantalla (monitor
  principal) y se coloca solo donde tengas la mano; si te sales, te acompaña. Se sigue la base de los dedos, no la punta, porque casi no se mueve al hacer la pinza.
* **Clic:** junta pulgar e índice y sepáralos. **Arrastrar:** mantén la pinza y mueve. **Doble clic:** dos pinzas seguidas.
  Los demás dedos pueden ir estirados o doblados.
* **Clic derecho:** junta pulgar y meñique, con los otros tres estirados.
* **Scroll:** junta índice y medio (los otros dos doblados) y sube o baja. **Sepáralos** para volver sin mover la página.
  El cursor se queda quieto mientras tanto. **Scroll** cambia la velocidad y **Scroll al revés**, el sentido.
* **Zona:** más pequeña = menos recorrido del brazo; más grande = más precisión.
* **Si la pinza no hace clic**, calibra. También puedes subir **Pinza** a mano, o bajarla si hace clic sola.
* **El mouse de verdad manda:** si lo mueves, la mano se aparta 0,8 s.
* **No se queda pulsado:** el botón se suelta si la cámara pierde la mano, si cierras la ventana o si se cortan los datos.
* Puedes tapar o minimizar la ventana: el seguimiento sigue.
* Mientras está activo, las manos no son el mando de SteamVR y el ratón por cabeza de la app del PC espera.

**Limitaciones:** no se puede arrastrar con el botón derecho. Windows no deja controlar así las ventanas abiertas como
administrador. Hay que compilar el proyecto de Windows: usa `build/windows/hand-tracking/Release/crvr_hand_mouse.exe`.

**Paquete sin instalar nada:** `release/package.mjs` crea un ZIP con todo dentro y `release/installer.iss` un instalador.
`.github/workflows/release-hands.yml` los hace en GitHub, los prueba y los deja en un release en borrador.

**Cómo funciona:** `public/calibration.js` calcula los límites, `public/hand-mouse.js` decide posición y botón (pruebas: `npm test`), `server.js` se lo pasa por
stdin a `crvr_hand_mouse.exe`, y este interpola a 125 Hz y usa `SendInput`.

## Cabeza en el visor: cómo funciona

* La red de pose da el cuerpo en 3D (en metros) y su posición en la imagen. La app busca dónde tiene que estar ese cuerpo
  para que se vea exactamente así desde la cámara (mínimos cuadrados con el modelo de cámara estenopeica):
  * la profundidad sale del tamaño de cabeza y hombros juntos;
  * girar la cabeza no se confunde con acercarse, porque el modelo 3D ya gira con ella.
* El driver toma como cero la primera muestra, cada recentrado y cada "Poner a cero". El desplazamiento se limita a
  ±50 cm (±60 cm en profundidad). Un salto de más de 20 cm entre fotogramas se descarta como falsa detección.
* La cámara va a 20–30 fps y el teléfono da poses mucho más a menudo. El driver interpola entre las dos últimas
  muestras, así que el movimiento es continuo, con unos 0,1 s de retraso total. Sirve para inclinarte, no para
  movimientos bruscos.
* La orientación sigue viniendo solo del teléfono.
* **Si no te ve** (la cara tapada o la app cerrada): mantiene la posición 1 s y luego vuelve despacio al centro. Al
  volver a verte, la transición también es suave.
* **La cámara debe estar delante de ti.** Si está muy a un lado, "acercarte" se confundiría en parte con moverte de lado.

## Mando en SteamVR (SteamVR Home, dashboard, juegos)

Con SteamVR abierto con nuestro visor, basta con tener abierta esta app con **Manos** marcado. El driver
`cardboardracing` escucha el UDP 47721 y, con el primer mensaje de manos, añade un **mando derecho**. Si no abres la
app, no aparece ningún mando nuevo.

* **Se presenta como un mando de Vive** (perfil y modelo que trae SteamVR), así que SteamVR Home, el dashboard y la
  mayoría de juegos ya saben usarlo.
* **Apuntar:** el rayo va de tus ojos a la punta de tu índice, así que apuntas a lo que tapa tu dedo. Si la cámara
  sigue tu cabeza, el rayo sale de su posición real.
* **Posición de la mano:** un plano fijo delante de ti (70 × 45 cm, a 45 cm y algo por debajo de los ojos), porque la
  cámara del notebook no se mueve con tu cabeza.
* **Pinza = gatillo:** a fondo con pinza y suelto sin ella. Sirve para pulsar botones del dashboard y coger objetos en
  Home.
  * No hay valores intermedios porque SteamVR decide el clic a partir del valor del gatillo con sus propios umbrales
    (el perfil de legado lo suelta por debajo de 0,05). Con un valor a medias el gatillo se quedaba pulsado. Comprobado
    con `crvr_devices`.
* **Sin mano** (o la app cerrada más de 0,4 s): el mando desaparece y se suelta el gatillo.
* **Limitaciones:**
  * no hay posición real de la mano ni rotación de la muñeca;
  * no hay trackpad ni grip, así que para teletransportarte en Home necesitas otra forma (por ejemplo, el teclado);
  * es solo una mano (la principal: la derecha si se ve).

## Varias ventanas

* Solo sigue una ventana a la vez. Si abres otra, esa toma el relevo y la anterior suelta la cámara y lo indica.
* Si abres la app con el servidor ya en marcha (doble clic otra vez), solo se abre una ventana nueva.
* Al reiniciar el servidor con una versión nueva, las ventanas abiertas se recargan solas.
* Las ventanas de versiones anteriores (sin cabeza) se rechazan para que no interfieran: ciérralas.

## Protocolo (para usarlo desde otra app)

Cada fotograma se envía como mensajes JSON a:

* **UDP** `127.0.0.1:47721`: un datagrama por mensaje. Es lo más sencillo desde C++ (driver de SteamVR).
* **WebSocket** `ws://127.0.0.1:47720/ws`: los clientes conectados reciben lo mismo.

### Mensaje `hands`

Uno por fotograma, si **Manos** está marcado:

```json
{
  "type": "hands", "v": 1, "t": 1765500000000, "frame": 1234, "fps": 30, "mirrored": true,
  "width": 1280, "height": 720,
  "indexTip": { "x": 0.412, "y": 0.537 },
  "pinch": false, "pinchStrength": 0.31,
  "hand": "Right",
  "hands": [{
    "handedness": "Right", "score": 0.97,
    "indexTip": { "x": 0.412, "y": 0.537 },
    "pinch": false, "pinchStrength": 0.31, "pinchRatio": 0.62,
    "landmarks": [[0.40, 0.80, 0.0], "… 21 puntos [x, y, z]"]
  }]
}
```

* `indexTip`, `pinch`, `pinchStrength` y `hand` de primer nivel son los de la **mano principal**: la derecha si está,
  si no la primera. Si no hay manos, `indexTip` vale `null`, `pinch` vale `false` y `pinchStrength` vale 0.
* **Coordenadas** `x, y` de 0 a 1 sobre la imagen. (0,0) es arriba a la izquierda **desde tu punto de vista** cuando
  `mirrored` es `true`.
* `z` es la profundidad relativa a la muñeca, en la misma escala que `x` (más negativo = más cerca de la cámara).
* **Puntos de cada mano:** 0 muñeca, 4 punta del pulgar, 8 punta del índice, 12 del medio, 16 del anular, 20 del
  meñique. Numeración completa en la documentación de MediaPipe Hands.
* `indexTip` va suavizado con un filtro One Euro (se puede desactivar). `landmarks` va sin suavizar.
* `pinchStrength` va de 0 a 1 (1 = dedos juntos). `pinchRatio` es la medida en bruto.

### Mensaje `pinch`

Se envía solo cuando la pinza cambia:

```json
{ "type": "pinch", "v": 1, "t": 1765500000000, "hand": "Right", "state": true, "x": 0.41, "y": 0.53 }
```

Si una mano desaparece con la pinza activa, se envía `state: false` (con `x` e `y` a `null`), así que el consumidor
nunca se queda con un "clic" pegado.

### Mensaje `head`

Uno por fotograma, si **Cabeza** está marcado. Es un objeto plano, sin anidar:

```json
{ "type": "head", "v": 1, "t": 1765500000000, "frame": 1234, "fps": 20, "present": true,
  "x": -0.0123, "y": 0.1410, "z": 0.7480, "zero": 0, "conf": 0.98 }
```

* `x, y, z`: centro de la cabeza respecto a la cámara, en metros:
  * `x` hacia tu derecha;
  * `y` hacia arriba;
  * `z` distancia a la cámara (aumenta al alejarte).
* Ya van multiplicados por **Movimiento** y **Profundidad** y suavizados con filtros One Euro.
* `present: false` cuando no se ve a nadie (entonces no van `x, y, z`).
* `zero` aumenta con cada "Poner a cero". El consumidor toma como cero la siguiente muestra.
* `conf`: visibilidad media de los puntos de la cabeza (0–1).

**Ejemplo de consumidor:** `node listen.js` escucha el UDP y muestra la punta del índice y los eventos de pinza.

## Herramientas de prueba (en `build/windows`, se compilan con el resto)

* `steamvr-driver/Release/crvr_devices.exe`: muestra en vivo lo que SteamVR recibe del driver, sin ponerse el visor:
  la posición del visor (la de la cámara) y la pose y el gatillo del mando de mano.
  Uso: `--seconds N --hz N --csv ruta`.
* `tracking-server/Release/crvr_fakehost.exe`: simula la app del PC y un teléfono quieto, para probar el driver sin
  teléfono. Uso: `--eye 1920x2160 --fps 120 --recenter-at S`. La app del PC debe estar cerrada.

## Mantenimiento

Para reinstalar las dependencias:

```
npm install
```

Versiones fijadas en `package.json`: `@mediapipe/tasks-vision` 0.10.21 y `ws` 8.18.3.

Para volver a bajar los modelos (float16), descárgalos a `models/` desde `storage.googleapis.com/mediapipe-models/`:

* `hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task`;
* `pose_landmarker/pose_landmarker_full/float16/1/pose_landmarker_full.task`.

Opciones del servidor:

* `--port 47720`: puerto de la página y del WebSocket;
* `--udp 47721`: puerto UDP de salida;
* `--mouse-exe ruta`: otro `crvr_hand_mouse.exe`;
* `--no-open`: no abre Chrome.
