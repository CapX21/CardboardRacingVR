// Estado del modo escritorio compartido entre hilos:
//   · el hilo de tracking llama a onPose() con cada muestra del teléfono (~200 Hz) y, con el ratón por cabeza activo,
//     mueve el cursor de Windows (SetCursorPos, píxeles físicos);
//   · el hilo de vídeo pide view() con la pose de cada frame para dibujar la pantalla virtual;
//   · la app cambia los ajustes y lee status().
// Atajos globales mientras el modo está activo: Ctrl+Alt+M activa/desactiva el ratón por cabeza, Ctrl+Alt+C centra
// (ninguno de los dos hace nada con la pantalla fija delante).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

#include "crvr/video/desktop_capture.h"
#include "crvr/video/desktop_math.h"

namespace crvr::video {

struct DesktopSettings {
    ScreenGeometry geometry;  // geometry.aspect lo fija la captura
    HeadMouseConfig mouse;
    bool headMouse = true;
    float ipdM = 0.063f;
};

struct DesktopStatus {
    bool active = false;       // el vídeo está en modo escritorio
    bool headLocked = false;   // pantalla fija delante (visor de dron): la cabeza no mueve nada
    bool headMouse = false;    // ratón por cabeza en uso (nunca con headLocked)
    bool handMouse = false;    // la mano mueve el mouse (seguimiento de manos): el ratón por cabeza espera
    bool hasPose = false;
    YawPitch head;             // cabeza respecto a la referencia
    int32_t cursorX = 0, cursorY = 0;  // última posición del cursor (píxeles físicos)
    DesktopRect output;
};

class DesktopController {
public:
    DesktopController() = default;
    ~DesktopController() { setActive(false); }
    DesktopController(const DesktopController&) = delete;
    DesktopController& operator=(const DesktopController&) = delete;

    void setSettings(const DesktopSettings& s);
    DesktopSettings settings() const;
    void setHeadMouse(bool on);
    void toggleHeadMouse() { setHeadMouse(!settings().headMouse); }
    // Pantalla fija delante de los ojos (visor de dron): la cabeza no mueve el ratón ni la pantalla y el cursor dibujado
    // es el del ratón físico. El ajuste "ratón por cabeza" se conserva para los otros modos.
    void setHeadLocked(bool on) { headLocked_ = on; }
    bool headLocked() const { return headLocked_.load(); }
    // La próxima pose pasa a ser la referencia (pantalla delante y cursor en el centro).
    // Con un manejador (realidad aumentada) el centrado lo pide el teléfono: recentra su tracking y la muestra marcada
    // recoloca a la vez la pantalla que dibuja él y la referencia del ratón aquí.
    void center();
    void setCenterHandler(std::function<void()> h);

    // El streamer lo activa al empezar en modo escritorio y lo desactiva al parar.
    void setActive(bool on);
    void setOutput(const DesktopRect& r, uint32_t width, uint32_t height);

    // Hilo de tracking. recentered: el teléfono acaba de recentrarse (flag de la muestra) → se recentra la pantalla.
    void onPose(const float q[4], bool recentered = false);
    DesktopViewState view(const float q[4]);  // hilo de vídeo
    DesktopStatus status() const;

private:
    void hotkeyLoop();
    ScreenGeometry geometryLocked() const;  // con el aspecto de la captura; requiere mtx_

    mutable std::mutex mtx_;
    DesktopSettings settings_;
    DesktopRect output_;
    uint32_t outW_ = 0, outH_ = 0;
    Quat ref_;
    bool haveRef_ = false;
    YawPitch lastHead_;
    bool hasPose_ = false;
    int32_t lastX_ = INT32_MIN, lastY_ = INT32_MIN;
    std::atomic<bool> centerPending_{true};
    std::atomic<bool> active_{false};
    std::atomic<bool> headLocked_{false};
    std::atomic<bool> handMouse_{false};  // lo actualiza hotkeyLoop() con el evento de crvr_hand_mouse.exe
    std::thread hotkeys_;
    std::function<void()> centerHandler_;  // protegido por mtx_
};

}  // namespace crvr::video
