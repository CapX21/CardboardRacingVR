# Protocolo Cardboard Racing VR — v1

Estado: **especificación (Fase 1)**. La implementación C++ (`crvr_protocol.h`) y Kotlin, con pruebas que usan
los vectores de esta página, se escriben en la Fase 2. Cualquier cambio de formato incrementa `version`.

## 1. Principios

* Binario, **little-endian**, estructuras empaquetadas con desplazamientos explícitos (sin depender del padding
  del compilador).
* El **teléfono es cliente**; el **PC es servidor**.
* Tres canales lógicos independientes para que el vídeo nunca retrase el tracking:

| Canal | Dirección principal | USB (adb reverse) | Wi-Fi / anclaje USB | Puerto por defecto |
|---|---|---|---|---|
| Descubrimiento | teléfono ⇄ PC | — | UDP broadcast | 47710 |
| Control | ambos | TCP | TCP | 47700 |
| Tracking | teléfono → PC | TCP | UDP | 47701 |
| Vídeo | PC → teléfono | TCP | TCP en la v1 (UDP previsto) | 47702 |

* En modo USB el PC escucha **solo en `127.0.0.1`** (adb reverse entrega allí). En Wi-Fi escucha en la interfaz
  LAN elegida; la regla de firewall se limita al perfil de red privada.
* Todos los sockets TCP con `TCP_NODELAY`.
* Sin cifrado (red local, latencia). El emparejamiento evita conexiones accidentales, no ataques.

## 2. Cabecera común (16 bytes)

| Offset | Tipo | Campo | Valor |
|---|---|---|---|
| 0 | u32 | `magic` | `0x52565243` (bytes `43 52 56 52` = "CRVR") |
| 4 | u8 | `version` | `1` |
| 5 | u8 | `type` | ver §3 |
| 6 | u16 | `flags` | 0 (reservado; bit 0 = fragmento FEC en el futuro) |
| 8 | u32 | `seq` | contador por canal y dirección, empieza en 0 |
| 12 | u32 | `payloadLen` | bytes que siguen a la cabecera |

* **TCP:** mensajes consecutivos; se lee la cabecera, se valida `magic`/`version` y se leen `payloadLen` bytes.
  Límites: control 64 KiB, vídeo 8 MiB. Un valor mayor cierra la conexión.
* **UDP:** un mensaje por datagrama; `payloadLen` debe ser `tamaño_datagrama − 16`. Tamaño máximo de
  datagrama: **1400 bytes** (margen bajo MTU 1500 para IPv6/VPN/anclaje).
* Cadenas (`str`): `u16` longitud en bytes + UTF-8, máximo 255 bytes salvo que se indique.

## 3. Tipos de mensaje

| Tipo | Nombre | Canal | Dirección |
|---|---|---|---|
| 0x01 | `DISCOVER` | descubrimiento | teléfono → broadcast |
| 0x02 | `ANNOUNCE` | descubrimiento | PC → teléfono (unicast) |
| 0x10 | `HELLO` | control | teléfono → PC |
| 0x11 | `HELLO_ACK` | control | PC → teléfono |
| 0x12 | `PAIR_CONFIRM` | control | PC → teléfono |
| 0x13 | `STREAM_CONFIG` | control | PC → teléfono |
| 0x14 | `STREAM_CONFIG_ACK` | control | teléfono → PC |
| 0x15 | `PHONE_STATS` | control | teléfono → PC (1 Hz) |
| 0x16 | `REQUEST_KEYFRAME` | control | teléfono → PC |
| 0x17 | `RECENTER` | control | ambos |
| 0x18 | `SET_PARAM` | control | ambos |
| 0x19 | `BYE` | control | ambos |
| 0x1A | `KEEPALIVE` | control | ambos (1 Hz) |
| 0x1B | `CHANNEL_BIND` | tracking / vídeo | teléfono → PC |
| 0x1C | `CHANNEL_BIND_ACK` | tracking / vídeo | PC → teléfono |
| 0x20 | `TRACKING` | tracking | teléfono → PC |
| 0x30 | `PING` | cualquiera (preferente: tracking) | ambos |
| 0x31 | `PONG` | el mismo que el `PING` | ambos |
| 0x40 | `VIDEO_FRAME` | vídeo (TCP) | PC → teléfono |
| 0x41 | `VIDEO_FRAGMENT` | vídeo (UDP) | PC → teléfono |

## 4. Relojes

* **Reloj del teléfono:** `System.nanoTime()` (`CLOCK_MONOTONIC`), en ns. Los timestamps de `SensorEvent`
  (base `elapsedRealtimeNanos`) se convierten restando el desfase `elapsedRealtimeNanos() − nanoTime()` medido
  al iniciar la sesión.
* **Reloj del PC:** `QueryPerformanceCounter` convertido a ns.
* `PING`: `u64 t0` (envío, reloj del emisor), `u32 pingId`.
  `PONG`: `u64 t0` (eco), `u32 pingId`, `u64 t1` (recepción del PING, reloj del receptor), `u64 t2` (envío del PONG).
  Con `t3` = recepción del PONG: `rtt = (t3 − t0) − (t2 − t1)`, `offset = ((t1 − t0) + (t2 − t3)) / 2`.
  El PC conserva el offset de las muestras de menor RTT (ventana de 5 s).
* La **latencia foto-a-fotón** se mide en el teléfono sin offset: `t_display − poseSampleTimeNs` (ambos en su reloj).

## 5. Descubrimiento y sesión

```
Teléfono                                   PC
  DISCOVER (broadcast :47710)  ───────►
                               ◄───────  ANNOUNCE (unicast)
  TCP connect :47700
  HELLO                        ───────►   valida versión / dispositivo
                               ◄───────  HELLO_ACK {result, sessionId, pairingCode?}
  [si pairing] usuario confirma el código en el PC
                               ◄───────  PAIR_CONFIRM {accepted, token}
  CHANNEL_BIND (tracking)      ───────►
  CHANNEL_BIND (vídeo, UDP: fija la IP:puerto del teléfono)
                               ◄───────  CHANNEL_BIND_ACK ×2
                               ◄───────  STREAM_CONFIG
  STREAM_CONFIG_ACK            ───────►
  TRACKING ... (continuo)      ───────►
                               ◄───────  VIDEO_FRAME / VIDEO_FRAGMENT ...
```

* `KEEPALIVE` cada 1 s en control; 3 s sin tráfico = sesión perdida.
* Reconexión del teléfono con espera 0,5 → 1 → 2 → 5 s (máximo). Al reconectar con token válido no se repite el
  emparejamiento. En modo USB no se pide emparejamiento (el cable implica presencia física).
* En USB no hay descubrimiento: el host ejecuta `adb reverse tcp:47700 tcp:47700` (y 47701, 47702) y el
  teléfono conecta a `127.0.0.1`.

## 6. Mensajes de control

### `DISCOVER` (0x01)
`u16 protocolVersion` · `u8[16] deviceId` · `str deviceName`

### `ANNOUNCE` (0x02)
`u16 protocolVersion` · `u8[16] hostId` · `u16 controlPort` · `u16 trackingPort` · `u16 videoPort` ·
`u8 pairingRequired` · `str hostName`

### `HELLO` (0x10)
| Campo | Tipo | Notas |
|---|---|---|
| protocolVersion | u16 | 1 |
| deviceId | u8[16] | UUID aleatorio persistente |
| transport | u8 | 1 = USB-ADB, 2 = Wi-Fi, 3 = anclaje USB |
| sensorFlags | u8 | bit0 giroscopio, bit1 acelerómetro, bit2 magnetómetro, bit3 game rotation vector, bit4 rotation vector |
| deviceModel | str | p. ej. `SM-S921B` |
| appVersion | str | |
| displayWidthPx, displayHeightPx | u16, u16 | en apaisado |
| xdpi, ydpi | f32, f32 | |
| maxSensorRateHz | u16 | medido/declarado para el giroscopio |
| refreshRateCount + refreshRates | u8 + f32[n] | modos de pantalla disponibles |
| decoderCount | u8 | |
| decoders[n] | — | `u8 codec` · `str name` · `u8 hardware` · `u8 lowLatency` · `u8 modeCount` · modos `{u16 w, u16 h, u16 maxFps}` |
| pairingToken | u8[16] | ceros si no está emparejado |

`codec`: 1 = H.264, 2 = HEVC, 3 = AV1. Los modos son los tamaños de frame estéreo total candidatos
(1920×1080, 2560×1440, 3840×2160 y los que añada la configuración) con el fps máximo que MediaCodec declara
para cada uno. **El PC no puede configurar un modo que no aparezca aquí.**

### `HELLO_ACK` (0x11)
`u16 protocolVersion` · `u8 result` (0 aceptado, 1 requiere emparejamiento, 2 versión incompatible,
3 ocupado, 4 denegado) · `u32 sessionId` · `u8[16] hostId` · `str hostName` · `u16 pairingCode` (0 si no aplica)

### `PAIR_CONFIRM` (0x12)
`u8 accepted` · `u8[16] pairingToken`

### `STREAM_CONFIG` (0x13)
| Campo | Tipo | Notas |
|---|---|---|
| configId | u32 | |
| codec | u8 | |
| videoTransport | u8 | 1 = TCP, 2 = UDP |
| streamWidth, streamHeight | u16, u16 | frame SBS total |
| fps | u16 | frecuencia del stream (= `Prop_DisplayFrequency_Float`) |
| bitrateKbps | u32 | |
| eyeFov[2] | 4 × f32 por ojo | `left, right, up, down` en **radianes, positivos hacia fuera** (sin convención de signos de OpenVR) |
| ipdMeters | f32 | IPD de render |
| overscan | f32 | fracción extra de FOV renderizado para la reproyección |
| displayHz | u16 | 0 = lo decide el teléfono |
| layout | u16 | 0 = estéreo side-by-side renderizado en el PC. 1 = **realidad aumentada**: escritorio plano mono (con cursor) a su resolución; el teléfono lo dibuja sobre su cámara, anclado en la habitación. 2 = **pantalla fija delante** (visor de dron): el mismo escritorio plano, que el teléfono dibuja siempre en el mismo sitio delante de los ojos (sin cámara, sin giro de cabeza ni reproyección). Con layout 1 y 2, `eyeFov[0]` lleva la geometría de la pantalla: `left` = ancho en grados, `right` = curvatura 0–1, `up` = distancia en metros (los cambios en vivo llegan por `SET_PARAM` `desktop.widthDeg`, `desktop.curvature`, `desktop.distance`; con layout 1, `ar.cameras` y `ar.depth` eligen el fondo) |

### `STREAM_CONFIG_ACK` (0x14)
`u32 configId` · `u8 result` (0 ok, 1 modo de decodificador no soportado, 2 otro) · `str message`

### `PHONE_STATS` (0x15), 1 Hz
`u32 framesReceived` · `u32 framesDecoded` · `u32 framesPresented` · `u32 framesDropped` · `u32 displayFrames` ·
`f32 decodeMsAvg` · `f32 decodeMsP95` · `f32 motionToPhotonMsAvg` · `f32 motionToPhotonMsP95` ·
`f32 trackingRateHz` · `u32 packetsLost` · `f32 batteryTempC` · `u8 batteryPercent` · `u8 thermalStatus`
(`PowerManager.THERMAL_STATUS_*`) · `u8 charging` · `u8 reserved`

### `REQUEST_KEYFRAME` (0x16)
`u32 lastGoodFrameIndex`. El PC fuerza un IDR (o invalida referencias). Máximo uno cada 100 ms.

### `RECENTER` (0x17)
`u8 mode` (0 = solo yaw, 1 = completo). Lo aplica el teléfono (envía orientación ya recentrada). El PC lo envía
cuando el usuario pulsa la tecla o el botón del volante asignado.

### `SET_PARAM` (0x18)
`str key` · `u8 valueType` (0 f64, 1 str, 2 bool) · valor. El **teléfono es la autoridad** para los ajustes de
tracking: aplica el valor (recortado a su rango) y devuelve el valor efectivo con otro `SET_PARAM`. Al conectar, el
teléfono envía todos sus valores actuales.

| Clave | Tipo | Rango / valores | Sentido |
|---|---|---|---|
| `tracking.source` | str | `gameRotationVector`, `fusion`, `fusionMag` | ambos |
| `tracking.sensitivityYaw` / `Pitch` / `Roll` | f64 | 0,25 – 3,0 (1 = real) | ambos |
| `tracking.invertYaw` / `Pitch` / `Roll` | bool | | ambos |
| `tracking.smoothing` | f64 | 0 (sin filtro) – 0,95 | ambos |
| `tracking.calibrate` | bool | `true` = calibrar el giroscopio ahora | PC → teléfono |
| `tracking.calibrated` | bool | estado de la calibración | teléfono → PC |
| `stats.sensorDelayMs` / `stats.sensorDelayMaxMs` | f64 | retardo sensor→app del último segundo (diagnóstico, 1 Hz) | teléfono → PC |
| `stats.video.fps` | f64 | frames entregados a la pantalla por segundo (1 Hz) | teléfono → PC |
| `stats.video.recvMs` / `recvP95Ms` | f64 | inicio del frame en el PC → frame completo recibido (media / p95 del último segundo, ms) | teléfono → PC |
| `stats.video.decodeMs` / `decodeP95Ms` | f64 | entrada al decodificador → imagen decodificada | teléfono → PC |
| `stats.video.displayMs` / `displayP95Ms` | f64 | inicio del frame en el PC → imagen entregada a la pantalla (ver nota) | teléfono → PC |
| `stats.video.poseToDisplayMs` / `poseToDisplayP95Ms` | f64 | muestra de tracking usada para el frame → imagen entregada | teléfono → PC |
| `stats.video.dropped` | f64 | frames descartados en el teléfono desde que empezó el stream | teléfono → PC |
| `stats.video.recoveryMs` | f64 | hueco detectado → IDR recibido (media del último segundo; −1 si no hubo) | teléfono → PC |
| `stats.video.decoder` | str | nombre del decodificador de MediaCodec en uso | teléfono → PC |
| `viewer.fovLeftDeg` / `fovRightDeg` / `fovDownDeg` / `fovUpDeg` | f64 | FOV visible del ojo izquierdo en grados; el derecho es el espejo izquierda↔derecha (Fase 4). El PC renderiza este FOV + 10 % | teléfono → PC |
| `viewer.name` | str | perfil en uso | teléfono → PC |
| `viewer.profile` | str | `v1`, `v2`, `flat`, `custom` (respuesta) o `url:<perfil Cardboard>` | ambos |
| `viewer.interLensMm` / `screenToLensMm` / `trayToLensMm` | f64 | 50–80 / 25–60 / 15–60; al cambiar uno el perfil pasa a `custom` | ambos |
| `viewer.k1` / `viewer.k2` | f64 | −0,5 – 1,5 | ambos |
| `viewer.reprojection` / `viewer.calibration` | bool | reproyección rotacional / rejilla de calibración | ambos |
| `stats.display.fps` | f64 | refrescos por segundo del render del visor | teléfono → PC |
| `stats.display.poseToPresentMs` / `…P95Ms` | f64 | muestra de tracking usada en la reproyección → presentación prevista (`FrameTimeline`) | teléfono → PC |
| `stats.display.pcToPresentMs` / `…P95Ms` | f64 | inicio del frame en el PC (o Present del driver) → primera presentación prevista | teléfono → PC |
| `ar.cameras` | f64 | cámaras del fondo de RA: 0 = principal y ultra (6DoF, 101°), 1 = solo la principal (6DoF), 2 = solo la ultra (101°, solo giro). Al cambiar, el teléfono reabre la cámara | PC → teléfono |
| `ar.depth` | bool | relieve del fondo de RA (solo con `ar.cameras` = 0) | PC → teléfono |
| `stats.ar` | str | estado de la RA para mostrar tal cual: cámaras, seguimiento y relieve (1 Hz, solo con layout 1) | teléfono → PC |
| `stats.display.renderMs` | f64 | p95 del render del visor por refresco | teléfono → PC |

Valor −1 = sin datos en ese segundo. Nota: "entregada a la pantalla" es el instante en que la imagen se pasa a la
`Surface` (`releaseOutputBuffer` con hora explícita). En el S24, `OnFrameRenderedListener` devuelve esa misma hora,
no la de presentación real, así que la presentación añade hasta un periodo de refresco más la composición; la Fase 4
medirá la presentación con el `FrameTimeline` de Android.

### `BYE` (0x19)
`u8 reason` · `str message`

### `CHANNEL_BIND` (0x1B) / `CHANNEL_BIND_ACK` (0x1C)
`u32 sessionId` · `u8 channel` (1 tracking, 2 vídeo). En UDP el PC toma la IP:puerto de origen como destino.

## 7. Tracking (0x20) — 48 bytes de payload

| Offset | Tipo | Campo |
|---|---|---|
| 0 | u64 | `sampleTimeNs` (reloj del teléfono) |
| 8 | f32[4] | `orientation` x, y, z, w — convención OpenVR (+X der., +Y arriba, −Z adelante), ya recentrada |
| 24 | f32[3] | `angularVelocity` rad/s, ejes del mundo OpenVR |
| 36 | u32 | `trackingFlags` |
| 40 | u32 | `lastPresentedFrameIndex` |
| 44 | u16 | `sampleRateHz` medido |
| 46 | u16 | reservado |

`trackingFlags`: bit0 válido · bit1 giroscopio calibrado · bits2–3 fuente (0 game rotation vector, 1 fusión
propia giro+acel, 2 rotation vector con magnetómetro, 3 fusión propia + magnetómetro) · bit4 recentrado aplicado
en esta muestra. **No hay campo de posición: el sistema es 3DoF.**

### Vector de prueba normativo `TRACKING`
`seq = 7`, `sampleTimeNs = 123456789012345`, `orientation = (0, 0.70710677, 0, 0.70710677)` (90° en Y),
`angularVelocity = (0, 1.5, 0)`, `trackingFlags = 3`, `lastPresentedFrameIndex = 42`, `sampleRateHz = 400`:

```
43 52 56 52 01 20 00 00 07 00 00 00 30 00 00 00
79 DF 0D 86 48 70 00 00 00 00 00 00 F3 04 35 3F
00 00 00 00 F3 04 35 3F 00 00 00 00 00 00 C0 3F
00 00 00 00 03 00 00 00 2A 00 00 00 90 01 00 00
```

## 8. Vídeo

### `VideoFrameHeader` — 48 bytes (precede al bitstream)

| Offset | Tipo | Campo |
|---|---|---|
| 0 | u64 | `poseSampleTimeNs` — reloj del teléfono; muestra de tracking usada (0 = desconocida, p. ej. patrón de prueba) |
| 8 | u64 | `poseTargetTimeNs` — instante de visualización para el que se predijo (0 = desconocido) |
| 16 | u32 | `frameIndex` |
| 20 | u32 | `bitstreamSize` |
| 24 | f32[4] | `renderOrientation` x, y, z, w — rotación de `mHmdPose` con la que se renderizó |
| 40 | u32 | `pcLatencyUs` — de `Present` al inicio del envío (composición + codificación) |
| 44 | u8 | `codec` |
| 45 | u8 | `frameFlags` — bit0 IDR, bit1 incluye parámetros (VPS/SPS/PPS), bit2 render en el PC (patrón de prueba o escritorio; tiempos del patrón), bit3 modo escritorio, bit4 escritorio plano (lo dibuja el teléfono: realidad aumentada o pantalla fija delante) |
| 46 | u16 | reservado |

Bitstream en formato **Annex-B**. Cada IDR repite los parámetros del códec (el teléfono configura MediaCodec con
el primer IDR). Layout de la imagen: **side-by-side**, ojo izquierdo en la mitad izquierda.

**Patrón de prueba** (`frameFlags` bit2): `poseTargetTimeNs` lleva el instante en que el PC empezó el frame, convertido
al reloj del teléfono con la sincronización PING/PONG; así el teléfono mide PC→recepción→decodificación→pantalla sin
estimaciones. `poseSampleTimeNs` es la muestra de tracking más reciente cuando empezó el frame.

**Frames de SteamVR** (Fase 5, sin bit2): `renderOrientation` es la rotación de `mHmdPose` de la capa base;
`poseSampleTimeNs` es la muestra del teléfono que dio esa pose (el driver la busca en su historial de poses);
`poseTargetTimeNs` es el instante del `Present` en el driver, en el reloj del teléfono.

**Pérdidas y recuperación** (implementado en la Fase 3): el teléfono descarta todo frame no IDR que no sea el
siguiente al último encolado (`frameIndex` consecutivo) y envía `REQUEST_KEYFRAME`; el PC fuerza un IDR en el
siguiente frame. Si el PC no puede enviar un frame (canal caído), también fuerza un IDR en cuanto vuelve el canal.
Medido en el S24 por USB con pérdidas simuladas: recuperación en 13–20 ms (1–2 frames a 72 fps).

**Transporte en la v1:** el vídeo va por TCP en ambos modos (USB con `adb reverse` de 47702; Wi-Fi directo a la IP del
PC). `VIDEO_FRAGMENT` por UDP queda
especificado pero **no implementado**: se hará si las mediciones por Wi-Fi lo justifican.

### `VIDEO_FRAME` (0x40, TCP)
Payload = `VideoFrameHeader` + bitstream.

### `VIDEO_FRAGMENT` (0x41, UDP)
Payload = cabecera de fragmento (16 bytes) + trozo de (`VideoFrameHeader` + bitstream):

| Offset | Tipo | Campo |
|---|---|---|
| 0 | u32 | `frameIndex` |
| 4 | u16 | `fragIndex` |
| 6 | u16 | `fragCount` |
| 8 | u32 | `frameTotalSize` |
| 12 | u32 | `fragOffset` |

Trozo máximo: 1400 − 16 − 16 = **1368 bytes**. Si falta un fragmento cuando ya llegó el frame siguiente
completo (o pasa 1 intervalo de frame), el frame se descarta, se descartan los dependientes hasta el próximo IDR y
se envía `REQUEST_KEYFRAME`. FEC (Reed-Solomon) queda reservado para una versión posterior si las pruebas en
Wi-Fi lo justifican.

## 9. Tráfico estimado

| Flujo | Tamaño | Tasa | Ancho de banda |
|---|---|---|---|
| Tracking | 64 B | 200–500 Hz | ≤ 32 KB/s |
| Control | < 200 B | ~2 Hz | despreciable |
| Vídeo | 30–100 Mbps según perfil | 60–120 fps | 4–12,5 MB/s |
