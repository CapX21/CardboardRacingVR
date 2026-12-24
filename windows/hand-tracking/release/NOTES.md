**Control the Windows mouse with your hand and a webcam.** No headset or phone needed. First public beta: feedback is very welcome.

1. Download and run **`@EXE@`** below. It installs only for your user and does not ask for administrator rights.
2. Open **RealityDesk Manos** and allow the camera.
3. Press **Calibrar** (calibrate) and follow the six gestures. It takes a minute.

| Gesture | Action |
|---|---|
| Open hand | Move the cursor |
| Thumb + index | Click, hold to drag |
| Thumb + little finger | Right click |
| Index and middle together, up or down | Scroll; spread them to move back without scrolling |

Prefer not to install? Extract `@ZIP@` and open `RealityDesk Manos.cmd`. The "Source code" files are only for developers.

`Ctrl+Alt+H` turns it on and off. To quit, close the black window in the taskbar. **Requires** 64-bit Windows 10 or 11, a webcam, and Chrome or Edge. The interface is in Spanish for now.

**Privacy:** video never leaves your PC and is not saved. The program only listens inside your computer.

**Unknown publisher warning:** the program is not signed, so Windows may show it. Only download it from this page. GitHub built these files from the public source code; you can check them:

```
gh attestation verify @EXE@ --repo bycaphub/RealityDesk
```

SHA-256:
- `@EXE@`: `@SHA_EXE@`
- `@ZIP@`: `@SHA_ZIP@`

**Known limits:** it cannot control windows running as administrator, low light makes it less reliable, and so far it has been tested on one PC and one webcam.

---

**En español:** controla el mouse con la mano y tu webcam. Descarga y ejecuta **`@EXE@`**, abre **RealityDesk Manos**, permite la cámara y pulsa **Calibrar**. Windows puede avisar de que el editor es desconocido porque el programa no está firmado; descárgalo solo desde esta página.
