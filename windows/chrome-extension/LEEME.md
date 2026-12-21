# Extensión de Chrome «Ver en el visor»

YouTube en el PC no ofrece ver los vídeos 360 en un visor (tampoco con Index o Steam Frame). Esta extensión añade un
botón **«Ver en el visor»** sobre cualquier vídeo y lo muestra en el visor de SteamVR (nuestro teléfono) con WebXR.

## Instalar (una vez)

1. En Chrome, abre `chrome://extensions`.
2. Activa **Modo de desarrollador** (arriba a la derecha).
3. Pulsa **Cargar descomprimida** y elige la carpeta `windows\chrome-extension` de este repositorio.

Si cambias el código, pulsa el botón de recargar de la extensión en `chrome://extensions` y recarga la web.

## Usar

1. Ten abiertos Cardboard Racing VR y SteamVR. Si solo abres SteamVR, el driver abre la app solo.
2. Pasa el ratón por encima del vídeo: arriba a la izquierda aparecen **Ver en el visor** y el selector de formato.
3. La primera vez Chrome pregunta si quieres usar tus dispositivos de realidad virtual: **Permitir**.
4. Teclas: **Esc** sale, **R** pone el frente donde miras. El resto (espacio, flechas, volumen) sigue controlando la
   web, que se reproduce también en la pantalla del PC con su sonido.

| Formato | Para qué |
|---|---|
| Auto | YouTube 360 → cubo EAC (o equirrectangular si el vídeo es 2:1); el resto → pantalla de cine |
| Pantalla de cine | Cualquier vídeo plano: pantalla de 4 m a 3 m delante de ti |
| 360° YouTube (cubo EAC) | El formato en que YouTube sirve el 360 en el PC |
| 360° (equirrectangular) | Vídeos 360 de otras webs o archivos 2:1 |
| 360° 3D (arriba/abajo) | 360 estereoscópico, ojo izquierdo arriba |
| 180° 3D (lado a lado) | VR180 estereoscópico, ojo izquierdo a la izquierda |
| 180° | 180 mono |

**Calidad en YouTube:** YouTube elige la resolución según el tamaño del reproductor (con el reproductor pequeño
servía 852×480). Para verlo nítido elige 2160p o 4K en la rueda de ajustes, o pon el reproductor en modo cine o a
pantalla completa antes de entrar.

## Límites

* Webs que protegen el vídeo (DRM, como Netflix) o que lo sirven sin CORS: la extensión avisa de que no puede leerlo.
* El 360 3D de YouTube llega en un formato de cubo estéreo que esta versión no separa por ojos: se ve en 2D.
* En iframes de otras webs (vídeos de YouTube incrustados) WebXR solo funciona si la web lo permite
  (`allow="xr-spatial-tracking"`). Si no, abre el vídeo en youtube.com.
