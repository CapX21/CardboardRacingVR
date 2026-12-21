# Informe de la Fase 1 — Investigación y arquitectura

Fecha: 2026-11-29 · Estado: **entregada** (es una fase de diseño; no incluye software de VR funcional).

## 1. Entregables

| Entregable | Archivo |
|---|---|
| Investigación técnica y respuestas a las 7 preguntas | [01-investigacion-tecnica.md](01-investigacion-tecnica.md) |
| Arquitectura, hilos, IPC, coordenadas, ADR | [02-arquitectura.md](02-arquitectura.md) |
| Protocolo binario v1 + vector normativo | [../protocols/PROTOCOL.md](../protocols/PROTOCOL.md), `tests/protocol-vectors/tracking_v1.hex` |
| Plan de desarrollo por fases con criterios de aceptación | [03-plan-desarrollo.md](03-plan-desarrollo.md) |
| Entorno, dependencias, licencias, compilación | [04-entorno-desarrollo.md](04-entorno-desarrollo.md) |
| Guía de AC / ACC (borrador) | [05-guia-simuladores.md](05-guia-simuladores.md) |
| Verificación del entorno (funcional) | `tools/check-environment.ps1` |
| Instalador de herramientas (solo plan si no se pasa `-Install`) | `tools/setup-dev-env.ps1` |
| Prueba de vectores del protocolo (funcional) | `tests/protocol-vectors/verify-vectors.ps1` |
| Esqueleto de carpetas `windows/*`, `android/*` | carpetas con `.gitkeep` y README por plataforma |

## 2. Pruebas realizadas

| Prueba | Resultado |
|---|---|
| Análisis sintáctico de los 3 scripts con el parser de PowerShell | 0 errores |
| `verify-vectors.ps1`: mensaje `TRACKING` construido campo a campo == `tracking_v1.hex` == bloque de `PROTOCOL.md`; lectura inversa (cabecera, timestamp, cuaternión unitario) | **8/8 PASS** |
| `check-environment.ps1` en este PC | Se ejecuta sin errores. 12 OK, 5 INFO, 4 AVISO, 8 FALTA (todas las FALTA son herramientas de compilación) |
| `setup-dev-env.ps1` | Solo se comprobó su sintaxis. **No se ejecutó** (instalaría software; requiere tu decisión) |
| Detección del teléfono | Galaxy S24 presente por USB (VID 04E8 / PID 6860) con interfaz ADB activa. Modelo exacto pendiente de `adb` |

## 3. Lo que no se pudo probar

* Nada en C++ ni en Kotlin: en este PC no hay MSVC, CMake, JDK ni Android SDK. Por eso la implementación del
  protocolo y todo el código de las Fases 2+ empieza cuando estén instaladas las herramientas.
* Ninguna medición de latencia, tasa de sensores o capacidades del decodificador del S24: requieren la app Android.

## 4. Problemas conocidos y riesgos

1. **Gráficos híbridos** (Radeon 610M + RTX 5070): el compositor de SteamVR debe correr en la NVIDIA (R1).
2. **Drivers de PhoneVR y VRidge** registrados en SteamVR, más la sección de iVRy (R2). No se ha tocado nada.
3. **Supersampling de SteamVR forzado al 300 %** (R3). No se ha tocado nada.
4. Con DirectMode, SteamVR no aplica reproyección: la reproyección del teléfono es obligatoria (R4).
5. El nombre de dispositivo del teléfono figura como "S24Plus" aunque es un S24; es solo cosmético (puedes
   cambiarlo en Ajustes → Acerca del teléfono). La app identificará el modelo por `Build.MODEL`.
6. ACC no está instalado (necesario en la Fase 7).

## 5. Decisiones que necesito de ti

* **Ahora:** instalar las herramientas (Git, CMake, VS Build Tools C++, Android Studio, Platform-Tools).
  Puedes ejecutar `tools\setup-dev-env.ps1 -Install` tú mismo o pedirme que lo lance (aparecerán las
  licencias y los avisos de UAC en tu escritorio).
* **En la Fase 4:** el modelo de tu visor Cardboard (si tiene código QR de perfil, mejor).
* **En la Fase 5:** permiso para desactivar PhoneVR/VRidge/iVRy en SteamVR y devolver el supersampling al 100 %.

## 6. Actualización 2026-11-30: herramientas instaladas

* Instalado con winget (licencias aceptadas a petición del usuario): Platform-Tools 37.0.3, Git 2.56.1,
  CMake 4.4.4, Visual Studio Build Tools 17.14.45 (MSVC + Windows SDK 10.0.26100), Android Studio 2026.2.2.
  Git falló en el primer intento (código 2, aviso de UAC sin aceptar) y se instaló al reintentar.
* Prueba de humo C++: CMake + MSVC 19.44 en C++20, `D3D11CreateDevice` correcto y `WSAStartup` 2.2 correcto.
* `adb devices -l`: S24 `SM-S921U` autorizado. Capacidades leídas en
  `tests/measurements/2026-11-29-s24-capacidades.md`.
* `check-environment.ps1`: 20 OK, 5 INFO, 3 AVISO, 1 FALTA. La FALTA es el **SDK de Android**, que se instala
  al completar el asistente inicial de Android Studio.

## 7. Próxima fase: Fase 2 — Tracking 3DoF

Primeros pasos, en este orden:
1. Instalar herramientas y verificar con `tools\check-environment.ps1` (adb debe listar el S24 como `device`).
2. Implementar `crvr_protocol.h` y su versión Kotlin con pruebas contra `tracking_v1.hex`.
3. App Android mínima: sensores + conversión a OpenVR + envío por TCP vía `adb reverse`.
4. App de Windows mínima (ImGui): recepción, cubo 3D, Hz y latencia.
5. Medir y registrar en `tests/measurements/`: tasa de sensores real del S24, latencia USB/Wi-Fi, deriva de yaw.
