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

## Features

- Move, click, double click, drag, right click and scroll with one hand
- Calibration wizard that adapts the gestures to your hand and camera
- Works with your fingers folded or extended, and with the window minimised
- Your real mouse always wins, and a click is released if the camera loses your hand
- Adjustable scroll speed and direction, pinch sensitivity and movement area
- Runs entirely on your PC: no account, no internet connection needed after downloading

## Tested on

| | |
|---|---|
| Laptop | ASUS ROG Strix G16 (G614PP) |
| Processor | AMD Ryzen 9 8940HX |
| Graphics | NVIDIA GeForce RTX 5070 Laptop |
| Memory | 16 GB |
| Camera | Built-in webcam, 1280×720, 20–30 fps depending on the light |
| System | Windows 11 Home, Chrome 159 |

This is the only PC it has been tested on, not the minimum requirement. The gestures were tuned with a real hand there; the calibration wizard is new and has only been tested with simulated hands so far. If you try it on another PC, please [tell us how it went](https://github.com/bycaphub/RealityDesk/issues).

**Privacy:** video never leaves your PC and is not saved. The program only listens inside your computer.

**Unknown publisher warning:** the program is not signed, so Windows may show it. Only download it from this page. GitHub built these files from the public source code; you can check them:

```
gh attestation verify @EXE@ --repo bycaphub/RealityDesk
```

SHA-256:
- `@EXE@`: `@SHA_EXE@`
- `@ZIP@`: `@SHA_ZIP@`

**Known limits:** it cannot control windows running as administrator, low light makes it less reliable.

---

**En español:** controla el mouse con la mano y tu webcam. Descarga y ejecuta **`@EXE@`**, abre **RealityDesk Manos**, permite la cámara y pulsa **Calibrar**. Windows puede avisar de que el editor es desconocido porque el programa no está firmado; descárgalo solo desde esta página.

**Características:** mover, clic, doble clic, arrastrar, clic derecho y scroll con una mano; asistente de calibración; funciona con la ventana minimizada; el mouse de verdad siempre manda; todo ocurre en tu PC, sin cuenta ni internet.

**Probado en:** ASUS ROG Strix G16 (G614PP), AMD Ryzen 9 8940HX, NVIDIA GeForce RTX 5070 Laptop, 16 GB de RAM, webcam integrada a 1280×720, Windows 11 Home y Chrome 159. Es el único PC donde se ha probado, no el requisito mínimo.
