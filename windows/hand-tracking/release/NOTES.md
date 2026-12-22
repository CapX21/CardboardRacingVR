**Control the Windows mouse with your hand and a webcam.** No headset, phone or installation needed. First public beta: feedback is very welcome.

1. Download `@ZIP@` below and extract the whole ZIP.
2. Open `RealityDesk Manos.cmd` and allow the camera.
3. Press **Calibrar** (calibrate) and follow the six gestures. It takes a minute.

| Gesture | Action |
|---|---|
| Open hand | Move the cursor |
| Thumb + index | Click, hold to drag |
| Thumb + little finger | Right click |
| Index and middle together, up or down | Scroll; spread them to move back without scrolling |

`Ctrl+Alt+H` turns it on and off. **Requires** 64-bit Windows 10 or 11, a webcam, and Chrome or Edge. The interface is in Spanish for now.

**Privacy:** video never leaves your PC and is not saved. The program only listens inside your computer.

**Unknown publisher warning:** the program is not signed, so Windows may show it. Only download it from this page. GitHub built this file from the public source code; you can check it:

```
gh attestation verify @ZIP@ --repo CapX21/RealityDesk
```

SHA-256: `@SHA256@`

**Known limits:** it cannot control windows running as administrator, low light makes it less reliable, and so far it has been tested on one PC and one webcam.

---

**En español:** controla el mouse con la mano y tu webcam. Extrae el ZIP entero, abre `RealityDesk Manos.cmd`, permite la cámara y pulsa **Calibrar**. Windows puede avisar de que el editor es desconocido porque el programa no está firmado; descárgalo solo desde esta página.
