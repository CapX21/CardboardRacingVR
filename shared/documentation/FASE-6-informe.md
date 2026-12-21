# Informe de la Fase 6 — Assetto Corsa

Fecha: 2026-11-30 · Estado: **Assetto Corsa se juega en el teléfono (hito H5)**. AC arranca en modo OpenVR, ve
"Cardboard Racing VR" como visor y su imagen llega al teléfono en estéreo con la cabina del coche. Funciona a 72 fps
en 1440p y en 4K, y a 90 fps en 1080p, sin frames repetidos.

Queda pendiente:
* probarlo con el visor puesto y conduciendo (calibración, mareo, escala; lo harás tú);
* medir en carrera: las cifras de §2 son con el coche parado en boxes.

## 1. Qué había fallado esta mañana y qué se ha corregido

Esta mañana abriste AC dos veces y lo cerraste a los ~25 s. Los logs indican que lo que viste era casi seguro un **gris
uniforme** en el teléfono. El driver lo provocaba:

1. **Pantalla gris (causa raíz).**
   * AC usa el universo de tracking "sentado". Nuestro HMD no declaraba universo ni chaperone, y el PC no tiene sala
     configurada (`chaperone_info.vrchap` no existe). El chaperone quedaba en error (estado 200) y SteamVR daba la pose
     "sentado" como **inválida**.
   * Con pose inválida, el compositor tapa la aplicación con su fundido de "tracking perdido". El color medido fue
     rgba (0,08, 0,10, 0,13, **1,0**), que en sRGB es exactamente el gris del teléfono.
   * AC renderizaba (su ventana espejo lo mostraba), pero con una cámara mal colocada.
   * `crvr_vrtest` funcionaba porque usa el universo "de pie", que sí era válido.
   * **Arreglo** (`driver_main.cpp`), como pide la documentación de drivers de OpenVR para drivers con tracking propio:
     - `Prop_CurrentUniverseId_Uint64` y un chaperone en memoria (`Prop_DriverProvidedChaperoneJson_String`);
     - sentado = cabeza en el origen; de pie = suelo 1,2 m por debajo; sin paredes visibles;
     - no se escribe ningún fichero de SteamVR.
   * Detalle: SteamVR exige la clave `jsonid`. La documentación dice `json_id`, y con esa clave lo rechaza
     ("jsonid was missing" en `vrserver.txt`).
   * Verificado:
     - chaperone en estado 1 (OK), pose sentado válida, pose de pie a 1,20 m;
     - fundido a 0 con AC;
     - captura del teléfono con la cabina en ambos ojos (`tests/measurements/capturas/fase6-ac-telefono.png`).
2. **Standby durante la carga.**
   * Con el teléfono quieto, SteamVR entraba en standby a los 5 s (`power.turnOffScreensTimeout`), incluso con
     `ShouldBlockStandbyMode`. Pasaba, por ejemplo, mientras AC carga el circuito.
   * **Arreglo**: sensor de proximidad virtual. El HMD declara `/proximity`, que vale `true` mientras el teléfono está
     conectado y el host vivo. Según la wiki de OpenVR ("Device sleep states"), un HMD con `/proximity = true` nunca
     duerme.
   * Verificado: no vuelve a aparecer "entering standby" con el teléfono conectado. El aviso de
     `/user/head/proximity` en `vrserver.txt` también desaparece.

## 2. Mediciones con Assetto Corsa

Configuración:
* AC (Steam) + Custom Shader Patch, modo OpenVR del lanzador oficial;
* Porsche 992 GT3 R en Silverstone International, contrarreloj, coche parado en boxes;
* gráficos del usuario: detalle del mundo 5, sombras 2048, AA 8×, post-proceso alto;
* RTX 5070 Laptop, HEVC por USB, teléfono S24 a 120 Hz.

Herramientas:
* `crvr_frametiming`: tiempos de frame del compositor, 90–120 s tras 30 s de calentamiento;
* `crvr_probe --steamvr`: host y estadísticas del teléfono.

| Perfil | Por ojo | fps de AC | GPU de AC p50 / p95 / p99 | Repetidos / descartados | Codificación p50 / p95 medio | Pose→pantalla (media / p95 medio) |
|---|---|---|---|---|---|---|
| Performance 1920×1080 @ 90 | 960×1080 | **90,0** (8.218 frames) | 4,2 / 4,6 / 4,9 ms | 0 / 0 | 1,3 / 1,9 ms | **15,4 / 20,6 ms** |
| Balanced 2560×1440 @ 72 | 1280×1440 | **72,0** (8.748 frames) | 5,7 / 6,4 / 6,8 ms | 0 / 3 | 2,9 / 6,3 ms | 19,8 / 25,6 ms |
| Quality 3840×2160 @ 72 | 1920×2160 | **72,0** (6.602 frames) | 9,0 / 9,0 / 9,2 ms | 0 / 0 | 4,3 / 5,0 ms | 21,0 / 25,2 ms |

Notas:
* **Reproyección de SteamVR: 0 en las tres.** El juego nunca bajó de los fps del visor.
* **Margen de GPU con el coche parado:**
  - 1440p72: 6,4 ms de 13,9 ms;
  - 4K72: 9,2 ms de 13,9 ms;
  - 1080p90: 4,9 ms de 11,1 ms.
  En carrera, con más coches, humo y movimiento, subirá. Hay que medirlo conduciendo (ver §5).
* **Bitrate real bajo (2–7 Mbps)** porque la imagen está casi quieta. En movimiento el CBR llegará al máximo
  configurado (30/40/60 Mbps), todos por debajo del tope de 70 Mbps del decodificador.
* **La codificación se ralentiza con el juego** (p95 de 6,3 ms en 1440p frente a ~5 ms sin juego). La copia y la
  conversión de la textura compiten con AC por la GPU (NVENC es hardware aparte). Todo sigue dentro del frame.
* **"Pose→pantalla"** es del sensor del teléfono a la entrega del frame a la pantalla, con el render del juego incluido.
  La percepción del giro es menor gracias a la reproyección rotacional del teléfono (Fase 4).
* Ficheros: `tests/measurements/fase6/` contiene, por perfil:
  - `frametiming-*.txt` (resumen cada 5 s);
  - `ac-frames-*.csv` (cada frame: GPU, intervalo, presentaciones, flags de reproyección);
  - `probe-*.txt` (host y teléfono).
  Capturas del teléfono en `tests/measurements/capturas/fase6-ac-telefono*.png`.

### Lo que AC recibe del visor (escala y FOV)

`crvr_frametiming` lo imprime al arrancar. Con el perfil Cardboard V2 y un 10 % de margen:

* FOV por ojo de 115,4° en horizontal (62,3° hacia fuera, 53,1° hacia dentro) y 108,9° en vertical;
* ojo→cabeza a ±31,5 mm (IPD 63 mm);
* render recomendado igual a la resolución del perfil.

La **escala del mundo** depende del IPD. Con 63 mm, AC dibuja la cabina a tamaño real. Si se ve grande o pequeña con
el visor puesto, se ajusta el IPD (no el FOV). El FOV debe coincidir con el de las lentes: se ajusta con la calibración
del visor de la Fase 4.

## 3. Recentrado con un botón del volante

* La app del PC lee volantes y mandos con **DirectInput 8** en modo de fondo y no exclusivo, sondeando a 125 Hz. Así
  convive con AC, que abre el volante en exclusiva para el force feedback.
* En la tarjeta "Orientación de la cabeza":
  1. pulsa "Asignar botón del volante";
  2. pulsa el botón que quieras.
  La asignación se guarda en `settings.ini` (`recenter.device`, `recenter.button`).
* Cada pulsación hace un "Recentrar (yaw)" del teléfono y muestra "Recentrado" en verde.
* Verificado: la app detecta el **G923** al arrancar (log: "Mando detectado para el botón de recentrado: G923 Racing
  Wheel…"). **No verificado**: la pulsación real de un botón, porque necesita tus manos.
* Alternativa dentro del juego: AC tiene su propio "reset VR" (Content Manager → Controles → Sistema). Con nuestro
  recentrado no hace falta.

## 4. Pruebas automáticas

* Windows:
  - `crvr_tests` pasa 18 casos y 723 comprobaciones;
  - todo compila en Release sin avisos (driver, app, probe, `crvr_vrtest`, `crvr_frametiming`).
* Prueba de punta a punta:
  - las tres sesiones de AC de §2;
  - el chaperone y la proximidad verificados con `crvr_frametiming` y `vrserver.txt`.
* Android: sin cambios en esta fase.

## 5. Problemas conocidos

1. **Medido parado.** El rendimiento en carrera (GPU, bitrate, codificación) está por medir. Mientras conduces:

   ```powershell
   build\windows\steamvr-driver\Release\crvr_frametiming.exe --wait-app 60 --warmup 20 --seconds 300 --csv ac-carrera.csv
   ```

2. **La vista arranca algo inclinada.** Pasa si el teléfono no estaba nivelado al recentrar: en las pruebas estaba
   sobre la mesa con un pitch de −10° a −23°. Con el visor puesto, recentra mirando al frente (botón del volante).
   Ajusta la altura del asiento con Ctrl + flechas en AC.
3. **FOV grande (115°) con 1280 px por ojo**, unos 11 px/°. En 4K sube a ~17 px/°, y la GPU va sobrada con el coche
   parado. Puede merecer la pena como perfil por defecto si en carrera se mantiene.
4. **La ventana espejo de AC** se abre a pantalla completa en el monitor (`video.ini`: FULLSCREEN=1, 1920×1080). No
   afecta al visor, pero gasta algo de GPU. No he cambiado tu configuración de AC.
5. Posición fija (3DoF), sin modelo de cuello. La cabeza no se desplaza al girar.
6. Como en la Fase 5: si cambias la resolución o los fps, reinicia SteamVR; el host debe estar abierto antes.

## 6. Uso con AC

1. Abre la app Cardboard Racing VR en el PC, con el teléfono conectado por USB.
2. En "Vídeo", elige "SteamVR (juegos)" y un perfil:
   * Balanced 2560×1440 @ 72 (recomendado para empezar);
   * Quality 3840×2160 @ 72;
   * Performance 1920×1080 @ 90 (menos latencia).
3. Pulsa "Iniciar SteamVR". Cuando el driver salga activo, pulsa "Enviar SteamVR al teléfono".
4. Arranca AC con el modo de render OpenVR:
   * lanzador oficial: opciones de vídeo, modo de cámara OpenVR (es lo que tienes ahora en `video.ini`);
   * o Content Manager: Ajustes → AC → Vídeo → Rendering mode = OpenVR.
5. Mira al frente y pulsa el botón de recentrado del volante.

## 7. Siguiente: Fase 7 — Assetto Corsa Competizione

ACC no está instalado. Hace falta instalarlo desde Steam (es tu cuenta: lo decides tú). Después:
* lanzamiento en modo SteamVR;
* ajustes de calidad y `engine.ini`;
* medición con `crvr_frametiming` con los 8 GB de VRAM.
