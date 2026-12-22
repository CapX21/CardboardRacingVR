# Third-party components

The MIT license in `LICENSE` covers this project's own code. These parts keep their own licenses.

**Included in this repository**

| Component | Where | License |
|---|---|---|
| Dear ImGui 1.93.0 | `windows/third_party/imgui` | MIT |
| doctest 2.5.3 | `windows/third_party/doctest` | MIT |
| OpenVR SDK 2.15.6 headers (Valve) | `windows/third_party/openvr` | BSD-3-Clause |
| nv-codec-headers 13.1.15.0 (`nvEncodeAPI.h`, NVIDIA) | `windows/third_party/nv-codec-headers` | MIT (in the header) |
| MediaPipe Hand / Pose Landmarker models (Google) | `windows/hand-tracking/models` | Apache-2.0 |
| Gradle Wrapper | `android/gradle/wrapper` | Apache-2.0 |

**Downloaded when you build or install**

| Component | License |
|---|---|
| Google ARCore SDK | Google's ARCore terms |
| ONNX Runtime | MIT |
| Qualcomm AI Runtime (`qnn-runtime`) | Qualcomm's own license: check it before distributing an APK |
| `@mediapipe/tasks-vision` | Apache-2.0 |
| `ws` | MIT |
| Node.js (only inside the RealityDesk Manos ZIP) | MIT and others, included in the ZIP |

**Not included:** the Depth Anything V2 Small model (Apache-2.0 upstream) compiled for Snapdragon. See
`shared/documentation/PROFUNDIDAD-RA.md` to generate it. Without it the app works, but the AR background has no relief.

Not affiliated with Google, Samsung, Valve, NVIDIA, Qualcomm or Kunos Simulazioni. Names are used only to describe
compatibility. Assetto Corsa images belong to their owners.
