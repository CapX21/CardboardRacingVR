# Informe de la Fase 2 — Tracking 3DoF

Fecha: 2026-11-30 · Estado: **cerrada por USB**. Funcional y medida en el Galaxy S24; comprobaste a mano que los ejes
siguen al teléfono. **Decisión: el transporte principal es el cable USB.** El modo Wi-Fi queda implementado y cubierto por
pruebas automáticas; su prueba real se aplaza (opcional, Fase 8).

## 1. Qué funciona (hito H1)

* El S24 envía su orientación al PC por **USB (adb reverse, TCP)** de forma continua y la app de escritorio la muestra
  en un visor 3D con yaw/pitch/roll, frecuencia, latencia, RTT, pérdidas y estado del teléfono.
* La app del PC prepara sola `adb reverse`, detecta el teléfono, lee la temperatura de la GPU (NVML) y lanza
  SteamVR/AC/ACC.
* Ajustes sincronizados en los dos sentidos (PC ⇄ teléfono): fuente de tracking, sensibilidad e inversión por eje,
  filtro de vibraciones, recentrado (yaw o completo) y calibración del giroscopio.
* Implementado y probado con pruebas automáticas, pero **no probado aún con el teléfono real**: Wi-Fi con descubrimiento
  automático, IP manual, emparejamiento con código y tracking por UDP.

## 2. Mediciones reales (USB, teléfono quieto sobre la mesa, Ahorro de energía activado)

| Fuente | Frecuencia | Latencia IMU→PC p50 / p95 / p99 / máx | Sensor→app (media) | Pérdidas | Deriva en reposo |
|---|---|---|---|---|---|
| Game Rotation Vector (sensor hub) | **200 Hz** (5,000 ms ± 0,002) | 7,0 / 8,2 / 8,9 / 12 ms | 5,8 ms | 0 de 4.050 | ≈ 0°/min (19 s) |
| Fusión propia (giroscopio + acelerómetro) | **477 Hz** (2,096 ms) | **4,2 / 5,0 / 6,0** / 8,9 ms | 3,3 ms | 0 de 8.799 | 0,47°/min → **0,13°/min** con corrección continua (61,6 s) |

* El transporte USB/adb añade **≈ 1 ms** (latencia total − retardo sensor→app). El resto es el tiempo que tarda Android en
  entregar la muestra a la app.
* RTT del canal de tracking por USB: 1,1–1,9 ms.
* Variación entre muestras separadas 50 ms en reposo: p95 0,13° con ambas fuentes.
* Datos en bruto: `tests/measurements/2026-11-30-usb-*.csv` y capacidades del teléfono en
  `tests/measurements/2026-11-29-s24-capacidades.md`.

**Comparación con los criterios de aceptación de la Fase 2:**

| Criterio | Objetivo | Resultado |
|---|---|---|
| Frecuencia de tracking | ≥ 200 Hz (≥ 400 si es posible) | ✅ 200 Hz (GRV) / 477 Hz (fusión) |
| Huecos | sin huecos > 20 ms | ✅ máx. 16 ms (GRV), 8,9 ms (fusión) |
| Latencia USB p95 | < 5 ms | ⚠️ 5,0 ms con fusión propia; 8,2 ms con GRV (el retardo es del sensor hub, no del USB) |
| Latencia Wi-Fi p95 | < 15 ms | ⏸ sin medir (aplazado: se usa cable) |
| Ejes y recentrado | correctos | ✅ pruebas unitarias con poses físicas + comprobación manual en movimiento (2026-11-30) |

## 3. Pruebas automáticas

| Conjunto | Resultado |
|---|---|
| C++ (doctest): protocolo, reloj NTP, estadísticas, ADB, persistencia y dos sesiones de red simuladas (USB/TCP; Wi-Fi/UDP con emparejamiento, pérdidas, rechazo y reconexión con token) | **15 casos, 644 comprobaciones, 0 fallos** (también vía `ctest`) |
| Kotlin protocolo: vector normativo idéntico al de C++, ida y vuelta de 20 mensajes, reensamblado TCP, rechazos, UTF-8 | **6/6** |
| Kotlin tracking: Euler, mapeo Android→OpenVR con poses físicas (yaw/pitch/roll y las dos orientaciones apaisadas), recentrado, sensibilidad/inversión, velocidad angular, filtro adaptativo, integración y corrección de inclinación de Mahony, calibrador, corrección continua de deriva | **11/11** |
| Vectores de protocolo (PowerShell) | 8/8 |

## 4. Compilación

Windows (MSVC 19.44, C++20, CRT estático):

```powershell
cmake -S windows -B build\windows -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build\windows --config Release
```

```powershell
ctest --test-dir build\windows -C Release --output-on-failure
```

Ejecutables: `build\windows\desktop-app\Release\CardboardRacingVR.exe` y
`build\windows\tracking-server\Release\crvr_probe.exe` (servidor en consola para mediciones).

Android (AGP 9.5.1, Gradle 9.8.2, compileSdk 37, minSdk 30, targetSdk 36; JDK de Android Studio):

```powershell
$env:JAVA_HOME = 'C:\Program Files\Android\Android Studio\jbr'; cd android; .\gradlew.bat assembleDebug testDebugUnitTest
```

```powershell
adb install -r android\app\build\outputs\apk\debug\app-debug.apk
```

Medir sin interfaz (USB):

```powershell
build\windows\tracking-server\Release\crvr_probe.exe --mode usb --seconds 30 --start-app --set tracking.source=fusion --csv tests\measurements\prueba.csv
```

## 5. Problemas conocidos

1. **Ahorro de energía activado y fluidez de movimiento "Estándar"** en el teléfono: las apps solo ven 60 Hz y la CPU va
   limitada. Las mediciones de esta fase se hicieron así; desactivarlo probablemente mejore algo la latencia.
   Necesario para la Fase 4 (120 Hz).
2. **La red Wi-Fi del PC está marcada como Pública** en Windows: el firewall bloqueará las conexiones entrantes del
   modo Wi-Fi hasta que se autorice. Por eso la prueba Wi-Fi está pendiente.
3. Si la pantalla del teléfono se apaga, Android para la app (y Samsung la congela): la sesión se cierra limpiamente y se
   reconecta al volver. En el visor, la pantalla se mantiene encendida mientras la app esté visible.
4. El Game Rotation Vector del sensor hub añade ~2,5 ms de latencia frente a la fusión propia, pero casi no deriva. La
   fusión propia deriva 0,13°/min en reposo (más en movimiento continuo; se corrige con el recentrado). Ambas fuentes son
   seleccionables; se elegirá la predeterminada con pruebas en el visor (Fase 4).
5. Las mediciones de deriva son cortas (19–62 s), no los 10 minutos del plan.
6. Las fuentes de la UI de Windows son Segoe UI y Consolas del sistema (no Inter/JetBrains Mono): sin archivos de
   fuentes que redistribuir.

## 6. Cierre

* **Prueba manual de ejes:** aprobada (yaw, pitch y roll siguen al teléfono en el visor 3D).
* **Wi-Fi:** no se prueba por ahora (prefieres cable). El código sigue compilando y con pruebas automáticas; para usarlo
  habría que autorizar el firewall (la red del PC es Pública) y medirlo.

## 7. Próxima fase: Fase 3 — Streaming de vídeo

Codificador NVENC (D3D11 → HEVC/H.264, baja latencia), patrón de prueba estéreo generado en el PC, transporte de vídeo
(TCP por USB, UDP fragmentado por Wi-Fi) y decodificación en el S24 con `c2.qti.hevc.decoder.low_latency`.
