# Relieve del fondo de realidad aumentada (2026-12-21)

Con las dos cámaras a la vez, el teléfono calcula a qué distancia está cada cosa y cada ojo ve el fondo desde su sitio.
Casilla "Relieve del fondo (profundidad)" (`desktop.arDepth`, `SET_PARAM ar.depth`).

## Cómo funciona

1. **Modelo** (`DepthNet`). Depth Anything V2 Small, 518×518, cuantizado w8a16, en el NPU (ONNX Runtime + QNN). Entra la
   imagen de la ultra y sale la inversa de la distancia, sin escala.
2. **Metros** (`StereoMatch`, `DepthGrid`). Las cámaras están a 1,6 cm: lo que se desplaza cada detalle entre ellas da su
   distancia real y con eso se ajusta la escala del modelo. Los puntos de ARCore no sirven con el teléfono quieto.
3. **Movimiento** (`DepthAlign`). El modelo da ~10 resultados por segundo y llega 50–130 ms tarde. En la GPU se busca cuánto
   se ha movido cada zona desde la imagen con la que se calculó, se lleva el relieve hasta la imagen actual y sus bordes se
   ajustan a los del color.
4. **Dibujo** (`VrRenderer`). Cada ojo busca la superficie a lo largo de su rayo. Lo que un objeto cercano tapaba se rellena
   con el fondo de al lado.

## Medido en el S24

| | |
|---|---|
| Modelo en el NPU | 35–40 ms |
| Ciclo completo | ~50 ms, ~10 por segundo (12 antes de seguir el movimiento) |
| Puntos entre cámaras | 240–380, error 0,8–1,1 px (1,5–1,6 px con el teléfono movido a otra vista) |
| Render del visor | p95 1,5–2,5 ms · GPU 46–54 % |

Seguimiento del movimiento, con un objeto real desplazado 14 px artificialmente (resultado correcto conocido): píxeles aún
mal en el lado que avanza **4,3 %** (16,5 % en la primera versión) y en el que se descubre **31,8 %** (51,3 %).

## Límites

- Solo Snapdragon 8 Gen 3 (NPU Hexagon V75). En otros teléfonos no hay relieve; lo demás funciona.
- Queda algún borde irregular en objetos cercanos sobre fondos con mucho contraste, y en la zona que un objeto deja al moverse.
- Sin comprobar con una mano real ni con la cabeza en movimiento.

## Regenerar el modelo compilado

El modelo compilado para el V75 va en `android/app/src/main/assets/depth`. No está en el repositorio: hay que generarlo una
vez con estos pasos (sin él la app funciona, pero sin relieve). Original: `depth_anything_v2-onnx-w8a16.zip` de Qualcomm AI Hub
(https://aihub.qualcomm.com/models/depth_anything_v2, versión 0.70.0).

1. `gradlew assembleDebug -PdepthCompile` e instalar.
2. Copiar `depth_anything_v2.onnx` y `.data` a `Android/data/com.cardboardracing.vr/files/depth` del teléfono.
3. `adb shell am start -n com.cardboardracing.vr/.depthprobe.DepthProbeActivity --ez compilar true`
4. Sacar con `adb shell run-as` los dos archivos de `files/depth-compilado` a `android/app/src/main/assets/depth`, y subir
   `versionCode` para que la app los vuelva a copiar.

## Licencias

- Modelo Depth Anything V2 **Small**: Apache 2.0 (los tamaños mayores no permiten uso comercial).
- ONNX Runtime: MIT.
- `qnn-runtime` (bibliotecas del NPU): licencia propia de Qualcomm. Revisarla antes de distribuir la app.
