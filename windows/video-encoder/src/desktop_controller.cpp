#include "crvr/video/desktop_controller.h"

#include <windows.h>

#include <chrono>
#include <cmath>

#include "crvr/common/log.h"

namespace crvr::video {

namespace {
Quat toQuat(const float q[4]) { return {q[0], q[1], q[2], q[3]}; }
}  // namespace

void DesktopController::setSettings(const DesktopSettings& s) {
    std::lock_guard lock(mtx_);
    settings_ = s;
}

DesktopSettings DesktopController::settings() const {
    std::lock_guard lock(mtx_);
    return settings_;
}

void DesktopController::setHeadMouse(bool on) {
    {
        std::lock_guard lock(mtx_);
        if (settings_.headMouse == on) return;
        settings_.headMouse = on;
    }
    if (on) center();  // al activarlo, el cursor empieza en el centro de la pantalla
    logInfo("Escritorio: ratón por cabeza {}", on ? "activado" : "desactivado");
}

void DesktopController::setActive(bool on) {
    if (active_.exchange(on) == on) return;
    if (on) {
        centerPending_ = true;
        hotkeys_ = std::thread([this] { hotkeyLoop(); });
    } else if (hotkeys_.joinable()) {
        hotkeys_.join();
    }
}

void DesktopController::setOutput(const DesktopRect& r, uint32_t width, uint32_t height) {
    std::lock_guard lock(mtx_);
    output_ = r;
    outW_ = width;
    outH_ = height;
}

ScreenGeometry DesktopController::geometryLocked() const {
    ScreenGeometry g = settings_.geometry;
    if (outW_ > 0 && outH_ > 0) g.aspect = static_cast<float>(outH_) / static_cast<float>(outW_);
    return g;
}

void DesktopController::onPose(const float q[4], bool recentered) {
    if (recentered) centerPending_ = true;
    if (!active_.load() || headLocked_.load()) return;  // pantalla fija delante: la cabeza no mueve el ratón
    const Quat head = toQuat(q);
    int32_t x = 0, y = 0;
    bool move = false;
    {
        std::lock_guard lock(mtx_);
        if (centerPending_.exchange(false) || !haveRef_) {
            ref_ = referenceFrom(head);
            haveRef_ = true;
        }
        const ScreenGeometry g = geometryLocked();
        const bool headMouse = settings_.headMouse && !handMouse_.load();
        const DesktopViewState v = computeDesktopView(ref_, head, headMouse, settings_.mouse, g);
        lastHead_ = v.head;
        hasPose_ = true;
        if (headMouse && output_.width() > 0) {
            x = output_.left + static_cast<int32_t>(std::lround(v.cursorU * static_cast<float>(output_.width() - 1)));
            y = output_.top + static_cast<int32_t>(std::lround(v.cursorV * static_cast<float>(output_.height() - 1)));
            move = x != lastX_ || y != lastY_;
            lastX_ = x;
            lastY_ = y;
        }
    }
    if (move) SetCursorPos(x, y);
}

DesktopViewState DesktopController::view(const float q[4]) {
    const Quat head = toQuat(q);
    std::lock_guard lock(mtx_);
    if (!haveRef_) {
        ref_ = referenceFrom(head);
        haveRef_ = true;
    }
    const ScreenGeometry g = geometryLocked();
    const bool headMouse = settings_.headMouse && !headLocked_.load() && !handMouse_.load();
    float ru = 0.5f, rv = 0.5f;
    if (!headMouse && output_.width() > 1 && output_.height() > 1) {
        POINT p{};
        if (GetCursorPos(&p)) {
            ru = static_cast<float>(p.x - output_.left) / static_cast<float>(output_.width() - 1);
            rv = static_cast<float>(p.y - output_.top) / static_cast<float>(output_.height() - 1);
        }
    }
    return computeDesktopView(ref_, head, headMouse, settings_.mouse, g, ru, rv);
}

DesktopStatus DesktopController::status() const {
    std::lock_guard lock(mtx_);
    DesktopStatus s;
    s.active = active_.load();
    s.headLocked = headLocked_.load();
    s.handMouse = handMouse_.load();
    s.headMouse = settings_.headMouse && !s.headLocked && !s.handMouse;
    s.hasPose = hasPose_;
    s.head = lastHead_;
    s.cursorX = lastX_ == INT32_MIN ? 0 : lastX_;
    s.cursorY = lastY_ == INT32_MIN ? 0 : lastY_;
    s.output = output_;
    return s;
}

void DesktopController::hotkeyLoop() {
    bool prevM = false, prevC = false;
    while (active_.load()) {
        const bool mods = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000);
        const bool m = mods && (GetAsyncKeyState('M') & 0x8000);
        const bool c = mods && (GetAsyncKeyState('C') & 0x8000);
        const bool locked = headLocked_.load();  // pantalla fija delante: no hay ratón por cabeza ni nada que centrar
        if (m && !prevM && !locked) toggleHeadMouse();
        if (c && !prevC && !locked) {
            center();
            logInfo("Escritorio: centrado");
        }
        // crvr_hand_mouse.exe mantiene este evento mientras la mano mueve el mouse (Windows lo borra si se cierra).
        HANDLE hand = OpenEventW(SYNCHRONIZE, FALSE, L"Local\\CRVR.HandMouse");
        if (hand) CloseHandle(hand);
        handMouse_ = hand != nullptr;
        prevM = m;
        prevC = c;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

}  // namespace crvr::video

namespace crvr::video {

void DesktopController::center() {
    std::function<void()> h;
    {
        std::lock_guard lock(mtx_);
        h = centerHandler_;
    }
    if (h) h();
    else centerPending_ = true;
}

void DesktopController::setCenterHandler(std::function<void()> h) {
    std::lock_guard lock(mtx_);
    centerHandler_ = std::move(h);
}

}  // namespace crvr::video
