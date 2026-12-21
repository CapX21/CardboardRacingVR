<p align="center"><img src="docs/images/banner.svg" alt="Cardboard Racing VR" width="100%"></p>

<p align="center">
  <a href="https://github.com/capr21/CardboardRacingVR/actions/workflows/ci.yml"><img src="https://github.com/capr21/CardboardRacingVR/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-2bd999" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/PC-Windows%2011%20%C2%B7%20C%2B%2B20-0078d4" alt="Windows 11, C++20">
  <img src="https://img.shields.io/badge/phone-Android%2011%2B%20%C2%B7%20Kotlin-3ddc84" alt="Android 11+, Kotlin">
</p>

<p align="center"><b>English</b> · <a href="README.es.md">Español</a></p>

Put your phone in a Cardboard-style viewer and SteamVR sees it as a headset. Cardboard Racing VR is a full pipeline written
from scratch for sim racing: a SteamVR driver, a low-latency video link over USB, and an Android app that handles head
tracking, lens distortion and reprojection.

![Assetto Corsa running in stereo on a Galaxy S24](docs/images/assetto-corsa.png)
<p align="center"><sub>Real capture from the phone: Assetto Corsa through SteamVR, 4K stream at 72 fps.</sub></p>

## What it does

- **SteamVR games on your phone.** Own OpenVR driver, no third-party streaming app in between.
- **Your desktop as a virtual screen**, in three ways: fixed in the room, locked in front of your eyes like a drone headset, or
  floating in your real room in augmented reality.
- **AR with two cameras at once.** ARCore tracks position with the main camera (6DoF) while the ultra-wide extends the
  background to 101°. Depth Anything V2 runs on the phone's NPU so each eye sees the room from its own place (Snapdragon 8
  Gen 3 only).
- **Hand and head tracking with your webcam** (MediaPipe, 100 % local): your hand becomes a SteamVR controller and leaning
  moves the view.
- **Lens calibration from the PC**, with named presets for each viewer.

## Measured, not promised

On a Galaxy S24 (Snapdragon) over USB, with an RTX 5070 Laptop:

| | Result |
|---|---|
| Assetto Corsa | 90 fps at 1080p, 72 fps at 1440p and 4K, with no SteamVR reprojection |
| Phone sensor → frame handed to the display | 15–21 ms on average, game render included |
| Head tracking | 200 Hz (up to 477 Hz with the built-in sensor fusion) |
| Stability | 1440p at 72 fps for 30 minutes with 0 dropped frames |

Assetto Corsa was measured with the car parked in the pits. How each number was obtained:
[phase reports](shared/documentation) (in Spanish).

## Status

This is a personal project that works on my hardware. It is not a finished product.

| Tested | Not tested yet |
|---|---|
| Galaxy S24 (SM-S921U), Android 16 | Other phones |
| NVIDIA GPU, Windows 11 | AMD and Intel GPUs: not supported, the encoder is NVENC |
| USB cable | Long sessions: comfort and heat |
| Assetto Corsa, SteamVR, WebXR in Chrome | Frame rate while racing; Assetto Corsa Competizione |
| Most tests: phone on a desk, checked with captures and logs | Hand controller, head position and AR while wearing the headset |

If you try it on another phone, please [open an issue](https://github.com/capr21/CardboardRacingVR/issues) with the model and
what happened, even if it failed.

## How it works

```mermaid
flowchart LR
  subgraph PC [Windows PC]
    G[Game] --> S[SteamVR]
    S --> D[OpenVR driver]
    D -- shared memory --> H[Host app<br/>NVENC]
  end
  subgraph Phone [Android phone]
    V[MediaCodec] --> R[Reprojection +<br/>lens distortion]
    I[IMU tracking]
  end
  H -- H.264 / HEVC over USB --> V
  I -- pose, 200 Hz --> H
  H -- pose --> D
```

The image is corrected with the newest head pose right before it is shown, so the view follows your head at the display's
rate even when the game runs slower.

## Try it

You need Windows 11, an NVIDIA GPU, SteamVR, an Android 11+ phone with USB debugging on, and a Cardboard-style viewer. For AR,
the viewer must leave the rear cameras uncovered.

Build with Visual Studio 2022 (C++ workload), CMake and Android Studio:

```powershell
git clone https://github.com/capr21/CardboardRacingVR.git
cd CardboardRacingVR
cmake -S windows -B build\windows -G "Visual Studio 17 2022" -A x64
cmake --build build\windows --config Release
```

```powershell
cd android
$env:JAVA_HOME = 'C:\Program Files\Android\Android Studio\jbr'
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
.\gradlew.bat assembleDebug
adb install -r app\build\outputs\apk\debug\app-debug.apk
cd ..
```

**Desktop mode:** connect the phone, open `build\windows\desktop-app\Release\CardboardRacingVR.exe` and press
"Enviar el escritorio al teléfono" (the app's interface is in Spanish).

**SteamVR:** with SteamVR closed, register the driver. The script backs up your SteamVR settings first, sets this headset as the
active one and turns off the PhoneVR, VRidge and iVRy drivers; `-Restore` undoes it.

```powershell
powershell -ExecutionPolicy Bypass -File tools\steamvr-setup.ps1
```

AR depth needs one extra step, because the compiled model is not in this repository:
[how to generate it](shared/documentation/PROFUNDIDAD-RA.md). Everything else works without it.

![PC app](docs/images/pc-app.png)

## Inside the repository

| Folder | Contents |
|---|---|
| [`windows/`](windows) | Host app, SteamVR driver, NVENC encoder, hand tracking, tests |
| [`android/`](android) | Phone app: tracking, decoding, headset rendering, AR |
| [`shared/protocols/`](shared/protocols/PROTOCOL.md) | Binary protocol, with C++ and Kotlin implementations |
| [`shared/documentation/`](shared/documentation) | Architecture, research, measurements (in Spanish) |

Good places to start reading: [architecture](shared/documentation/02-arquitectura.md),
[running ARCore and the ultra-wide camera together](shared/documentation/CAMARAS-SIMULTANEAS.md) and
[on-device depth](shared/documentation/PROFUNDIDAD-RA.md).

## Credits

Made by [Fernando Caprile](https://github.com/capr21), with much of the code written with the help of Claude (Anthropic).

Thanks to Dear ImGui, OpenVR, nv-codec-headers, doctest, ONNX Runtime, MediaPipe and Depth Anything V2.
[ALVR](https://github.com/alvr-org/ALVR) was a reference for how a streaming driver fits into SteamVR; no code was taken from it.

[MIT](LICENSE). Third-party parts keep their own licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
