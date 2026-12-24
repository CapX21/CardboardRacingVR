<p align="center"><img src="docs/images/banner.svg" alt="RealityDesk" width="100%"></p>

<p align="center">
  <a href="https://github.com/bycaphub/RealityDesk/actions/workflows/ci.yml"><img src="https://github.com/bycaphub/RealityDesk/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-2bd999" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/PC-Windows%2011%20%C2%B7%20C%2B%2B20-0078d4" alt="Windows 11, C++20">
  <img src="https://img.shields.io/badge/phone-Android%2011%2B%20%C2%B7%20Kotlin-3ddc84" alt="Android 11+, Kotlin">
</p>

<p align="center"><b>English</b> · <a href="README.es.md">Español</a></p>

**Your whole PC in front of your eyes, using the phone you already own.** Put an Android phone in a Cardboard-style viewer and
use your Windows desktop on a virtual screen, in your real room through augmented reality, or play SteamVR games. A webcam
follows your hands, so you can move the mouse, click and scroll with gestures.

RealityDesk started as *Cardboard Racing VR*, a SteamVR headset for sim racing. The same low-latency pipeline turned out to be just as
useful for the rest of the computer, so the project grew into desktop, AR and hand control. SteamVR is still a core part.

[Features](#features) · [Gestures](#hand-gestures) · [Measurements](#measured-not-promised) · [Status](#status) ·
[How it works](#how-it-works) · [Try it](#try-it)

![Assetto Corsa running in stereo on a Galaxy S24](docs/images/assetto-corsa.png)
<p align="center"><sub>Real capture from the phone: Assetto Corsa through SteamVR, 4K stream at 72 fps.</sub></p>

## Features

| | |
|---|---|
| **Virtual desktop** | Your main monitor on a screen fixed in the room, locked in front of your eyes like a drone headset, or floating in your real room. Size, curvature and distance adjust live |
| **Augmented reality** | ARCore tracks position with the main camera (6DoF) while the ultra-wide extends the background to 101°. Three camera modes trade field of view for tracking |
| **Depth on the phone** | Depth Anything V2 runs on the phone's NPU, so each eye sees the room from its own place (Snapdragon 8 Gen 3 only) |
| **Hand control** | Move the Windows mouse, click, drag and scroll with one hand in front of a webcam. In SteamVR, the hand acts as a controller instead |
| **Head control** | Point with your head on the virtual desktop; lean to move the view in SteamVR |
| **SteamVR headset** | Own OpenVR driver, NVENC video over USB, and lens correction and reprojection on the phone. No third-party streaming app in between |
| **Lens calibration** | Guided from the PC, with named presets for each viewer |

Hand and head tracking use MediaPipe and run entirely on your PC: the webcam video never leaves it.

## Hand gestures

| Gesture | Action |
|---|---|
| Move the open hand | Move the cursor |
| Pinch thumb and index finger | Left click; hold to drag, twice to double-click |
| Pinch thumb and little finger | Right click |
| Index and middle fingers together, up or down | Scroll; spread them to move back without scrolling |

`Ctrl+Alt+H` turns it on and off from any program. The physical mouse always wins, and a click is released if the camera loses
your hand. It runs on the PC so the phone does not get any hotter. Windows does not let it control programs opened as
administrator. Setup and settings: [hand tracking guide](windows/hand-tracking/LEEME.md) (in Spanish).

## Measured, not promised

On a Galaxy S24 (Snapdragon) over USB, with an RTX 5070 Laptop:

| | Result |
|---|---|
| Assetto Corsa | 90 fps at 1080p, 72 fps at 1440p and 4K, with no SteamVR reprojection |
| Phone sensor → frame handed to the display | 15–21 ms on average, game render included |
| Head tracking | 200 Hz (up to 477 Hz with the built-in sensor fusion) |
| Stability | 1440p at 72 fps for 30 minutes with 0 dropped frames |

The webcam tracks hands at 20–30 fps depending on the light, and the cursor is interpolated at 125 Hz.

Assetto Corsa was measured with the car parked in the pits. How each number was obtained:
[phase reports](shared/documentation) (in Spanish).

## Status

This is a personal project in active development. It works on my hardware and is not a finished product.

| Tested | Not tested yet |
|---|---|
| Galaxy S24 (SM-S921U), Android 16 | Other phones |
| NVIDIA GPU, Windows 11 | AMD and Intel GPUs: not supported, the encoder is NVENC |
| USB cable | Long sessions: comfort and heat |
| Mouse gestures with a real hand and a laptop webcam, without the headset (ASUS ROG Strix G16, Ryzen 9 8940HX, RTX 5070 Laptop, 16 GB) | Mouse gestures while wearing the headset |
| Assetto Corsa, SteamVR, WebXR in Chrome | Frame rate while racing; Assetto Corsa Competizione |
| Most tests: phone on a desk, checked with captures and logs | SteamVR hand controller, head position and AR while wearing the headset |

If you try it on another phone, please [open an issue](https://github.com/bycaphub/RealityDesk/issues) with the model and
what happened, even if it failed.

## How it works

```mermaid
flowchart LR
  W[Webcam] --> T
  subgraph PC [Windows PC]
    T[Hand and head tracking<br/>MediaPipe] -- mouse, clicks, scroll --> K[Windows desktop]
    T -- hand and head pose --> D
    K -- screen capture --> H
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

| To use | You need |
|---|---|
| Virtual desktop | Windows 11, an NVIDIA GPU, an Android 11+ phone with USB debugging on, a Cardboard-style viewer |
| AR | Also a phone with ARCore, and a viewer that leaves the rear cameras uncovered |
| SteamVR games | Also SteamVR |
| Hand gestures | A webcam, Chrome and [Node.js](https://nodejs.org). They also work without a phone |

The programs inside still carry the original name, *Cardboard Racing VR*.

Build with Visual Studio 2022 (C++ workload), CMake and Android Studio:

```powershell
git clone https://github.com/bycaphub/RealityDesk.git
cd RealityDesk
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

> [!WARNING]
> **Prefer the USB cable.** The optional Wi-Fi mode is not encrypted: anyone on the same network could see the image from your PC,
> or interrupt it. Use it only on a private network you trust, never on public Wi-Fi. In USB mode the app only listens inside your
> computer.

**Hand gestures:** run this once, then open `Iniciar seguimiento de manos.cmd` in that folder, allow the camera and press
`Ctrl+Alt+H`.

```powershell
npm ci --prefix windows\hand-tracking
```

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

Made by [Fernando Caprile](https://github.com/bycaphub), with much of the code written with the help of Claude (Anthropic).

Thanks to Dear ImGui, OpenVR, nv-codec-headers, doctest, ONNX Runtime, MediaPipe and Depth Anything V2.
[ALVR](https://github.com/alvr-org/ALVR) was a reference for how a streaming driver fits into SteamVR; no code was taken from it.

[MIT](LICENSE). Third-party parts keep their own licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
