# 04 · Entorno de desarrollo, dependencias y compilación

## 1. Estado actual de este PC (actualizado 2026-11-30)

| Herramienta | Estado | Necesaria para |
|---|---|---|
| MSVC (Visual Studio Build Tools 17.14.45, carga VCTools) + Windows SDK 10.0.26100 | **OK** (prueba C++20/D3D11/Winsock compilada y ejecutada) | Driver y app de Windows |
| CMake | **OK** (3.31.6 incluido en VS; 4.4.4 de winget como portable) | Build de Windows |
| Git | **OK** 2.56.1 | Control de versiones, dependencias fijadas |
| Android Studio 2026.2.2 (con JDK "JBR") | **OK** | App Android |
| Android SDK | **Falta**: se instala al completar el asistente inicial de Android Studio | Compilar la app |
| Platform-Tools (`adb` 37.0.3) | **OK**; el S24 aparece como `device` | Instalar, depurar, modo USB |
| .NET | Solo runtimes 6/8 (sin SDK) | No se usa |
| Python | Solo el alias de Microsoft Store | No se usa |
| Driver NVIDIA 621.24 + `nvEncodeAPI64.dll` | OK | NVENC |
| SteamVR 2.18.4, Assetto Corsa | OK | Fases 5–6 |
| Assetto Corsa Competizione | No instalado | Fase 7 |

Para revisarlo en cualquier momento:

```powershell
powershell -ExecutionPolicy Bypass -File tools\check-environment.ps1
```

## 2. Instalación de herramientas

El script `tools\setup-dev-env.ps1` muestra el plan y solo instala si se ejecuta con `-Install`
(usa `winget`, pedirá aceptar licencias y elevar permisos; ~10 GB de descarga en total):

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup-dev-env.ps1
```

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup-dev-env.ps1 -Install
```

Paquetes (IDs verificados en el repositorio `winget` el 2026-11-29):

| Paquete | ID winget | Versión listada |
|---|---|---|
| Visual Studio Build Tools 2022 + carga VCTools (con componentes recomendados: MSVC x64, Windows SDK, CMake) | `Microsoft.VisualStudio.2022.BuildTools` | 17.14.45 |
| Git | `Git.Git` | 2.56.1 |
| CMake | `Kitware.CMake` | 4.4.4 |
| Android Studio | `Google.AndroidStudio` | 2026.2.2.11 |
| Android Platform-Tools (adb independiente) | `Google.PlatformTools` | 37.0.3 |

Después de instalar Android Studio, abrirlo una vez y completar el asistente (instala el SDK en
`%LOCALAPPDATA%\Android\Sdk`).

## 3. Preparar el Galaxy S24

1. Ajustes → Acerca del teléfono → Información de software → tocar 7 veces **Número de compilación**.
2. Ajustes → Opciones de desarrollador → activar **Depuración USB**.
3. Conectar el cable al PC y aceptar la huella RSA en el teléfono ("Permitir siempre desde este equipo").
4. Comprobar: `adb devices -l` debe listar el teléfono como `device` (no `unauthorized`).
5. Recomendado durante las sesiones: excluir la app de la optimización de batería.

## 4. Preparar el PC para VR (se aplicará en la Fase 5, no antes)

* **GPU del compositor (riesgo R1):** en Armoury Crate, modo de GPU "Ultimate"/solo dGPU durante las sesiones VR,
  o en Configuración de Windows → Pantalla → Gráficos, "Alto rendimiento" para `vrserver.exe`,
  `vrcompositor.exe` y el ejecutable del juego.
* **Supersampling de SteamVR (riesgo R3):** ahora mismo está forzado al 300 %. Hay que devolverlo al 100 %.
* **Drivers en conflicto (riesgo R2):** PhoneVR, VRidge e iVRy están registrados. Se desactivarán con tu
  confirmación cuando probemos el driver.
* **Firewall:** en modo Wi-Fi, permitir `CardboardRacingVR.exe` solo en redes privadas.

## 5. Dependencias y licencias

| Dependencia | Licencia | Dónde | Cómo se obtiene | Fase |
|---|---|---|---|---|
| OpenVR SDK **v2.15.6** (`openvr_driver.h`) | BSD-3-Clause | driver | CMake FetchContent con tag fijado | 5 |
| Dear ImGui (backend Win32 + D3D11) | MIT | desktop-app | FetchContent con tag fijado al empezar la fase | 2 |
| `nv-codec-headers` (`nvEncodeAPI.h`) | MIT | video-encoder | FetchContent con tag compatible con el driver instalado | 3 |
| NVENC runtime `nvEncodeAPI64.dll` | Incluido en el driver NVIDIA | video-encoder | Carga dinámica | 3 |
| NVML `nvml.dll` (temperatura GPU) | Incluido en el driver NVIDIA | desktop-app | Carga dinámica, 3 funciones declaradas a mano | 2–3 |
| doctest | MIT | tests C++ | FetchContent | 2 |
| Android Platform-Tools (`adb`) | Licencia del SDK de Android (binarios) | desktop-app (en tiempo de ejecución) | Instalación del usuario; no se redistribuye por ahora | 2 |
| AndroidX / Kotlin stdlib | Apache-2.0 | Android | Gradle | 2 |
| JUnit | EPL-1.0 / EPL-2.0 | tests Android | Gradle | 2 |
| Google Cardboard SDK (opcional) | Apache-2.0 | cardboard-renderer | Decisión en Fase 4 | 4 |
| ZXing (opcional, QR de visores) | Apache-2.0 | configuration | Decisión en Fase 4 | 4 |
| Fuentes Inter / JetBrains Mono | OFL-1.1 | UI | Incluidas en el repo | 2 |

Estado real (2026-11-30):
* `nv-codec-headers` n13.1.15.0 y las cabeceras de OpenVR v2.15.6 están incluidas en `windows/third_party`, con su
  licencia y `VERSION.txt`.
* `openvr_api.dll` no se incluye: la app de prueba `crvr_vrtest` usa la de la instalación de SteamVR.
* No se usa AndroidX ni el SDK de Cardboard. El modelo de lentes es una implementación propia del formato abierto de
  Cardboard.

No se usan: código de PhoneVR ni Moonlight (GPL-3), servicios en la nube, APIs de pago, telemetría externa.

## 6. Convenciones de código en Windows

* Definir `WIN32_LEAN_AND_MEAN` y `NOMINMAX` para todo el proyecto (en CMake, `add_compile_definitions`) e
  incluir `<winsock2.h>` antes que cualquier cabecera que arrastre `<windows.h>` (`d3d11.h`, `dxgi.h`...).
  Sin esto, `winsock.h` y `winsock2.h` chocan (errores C2375). Comprobado el 2026-11-30 con la prueba de humo.
* Generador CMake: `Visual Studio 17 2022`, plataforma `x64`.

## 7. Compilación (verificada en la Fase 2, 2026-11-30)

Versiones fijadas: AGP 9.5.1 (Kotlin integrado), Gradle 9.8.2 (wrapper con SHA-256 fijado), compileSdk 37, minSdk 30,
targetSdk 36, Dear ImGui 1.93.0 y doctest 2.5.3 (incluidos en `windows/third_party`). Gradle necesita
`JAVA_HOME` apuntando al JDK de Android Studio (`C:\Program Files\Android\Android Studio\jbr`) y
`android/local.properties` con `sdk.dir` (no se versiona).

Windows:

```powershell
cmake -S windows -B build\windows -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build\windows --config Release
```

```powershell
ctest --test-dir build\windows -C Release --output-on-failure
```

Android:

```powershell
cd android; .\gradlew.bat assembleDebug test
```

```powershell
adb install -r android\app\build\outputs\apk\debug\app-debug.apk
```
