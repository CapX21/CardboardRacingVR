# windows/

PC side. C++20, CMake, MSVC x64, Direct3D 11, Dear ImGui, NVENC.

| Folder | Output | What it does |
|---|---|---|
| `desktop-app/` | `CardboardRacingVR.exe` | Host process: UI, session, video, settings |
| `tracking-server/` | static library, `crvr_probe.exe` | Tracking sockets, clock offset, pairing, desktop and test streaming |
| `video-encoder/` | static library | NVENC with D3D11 input (H.264/HEVC), desktop capture, stereo rendering |
| `common/` | static library | Driver ↔ host shared memory, log, paths, math |
| `steamvr-driver/` | `driver_cardboardracing.dll` | OpenVR HMD, direct mode, poses, hand controller |
| `hand-tracking/` | Node + browser page | Webcam hand and head tracking (MediaPipe) |
| `chrome-extension/` | extension | Watch web videos in the headset through WebXR |
| `tests/` | `crvr_tests.exe` | Unit tests (doctest) |
