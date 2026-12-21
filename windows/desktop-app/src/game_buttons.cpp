#include "game_buttons.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>

#include "crvr/common/log.h"

namespace crvr::app {
namespace {

using Microsoft::WRL::ComPtr;

std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string guidString(const GUID& g) {
    wchar_t buf[64]{};
    StringFromGUID2(g, buf, 64);
    return narrow(buf);
}

struct Device {
    GUID guid{};
    std::string guidStr, name;
    ComPtr<IDirectInputDevice8W> dev;
    uint8_t prev[128]{};
    bool havePrev = false;
    bool seen = false;
};

BOOL CALLBACK enumCb(LPCDIDEVICEINSTANCEW inst, LPVOID ctx) {
    static_cast<std::vector<DIDEVICEINSTANCEW>*>(ctx)->push_back(*inst);
    return DIENUM_CONTINUE;
}

}  // namespace

void GameButtons::start() {
    if (thread_.joinable()) return;
    stop_ = false;
    thread_ = std::thread([this] { run(); });
}

void GameButtons::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void GameButtons::setBinding(const ButtonBinding& b) {
    std::lock_guard lock(mtx_);
    binding_ = b;
}

ButtonBinding GameButtons::binding() const {
    std::lock_guard lock(mtx_);
    return binding_;
}

void GameButtons::beginLearn() {
    learnedReady_ = false;
    learning_ = true;
}

bool GameButtons::takeLearned(ButtonBinding* out) {
    if (!learnedReady_.exchange(false)) return false;
    std::lock_guard lock(mtx_);
    *out = learned_;
    return true;
}

std::vector<std::string> GameButtons::deviceNames() const {
    std::lock_guard lock(mtx_);
    return names_;
}

std::string GameButtons::lastError() const {
    std::lock_guard lock(mtx_);
    return error_;
}

void GameButtons::run() {
    // SetCooperativeLevel exige una ventana de nivel superior; con DISCL_BACKGROUND no hace falta que sea visible.
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"CRVR input", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    ComPtr<IDirectInput8W> di;
    if (!hwnd || FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                                           reinterpret_cast<void**>(di.GetAddressOf()), nullptr))) {
        std::lock_guard lock(mtx_);
        error_ = "DirectInput no disponible";
        if (hwnd) DestroyWindow(hwnd);
        return;
    }

    std::vector<Device> devices;
    auto lastEnum = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    while (!stop_) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);

        const auto now = std::chrono::steady_clock::now();
        if (now - lastEnum > std::chrono::seconds(2)) {
            lastEnum = now;
            std::vector<DIDEVICEINSTANCEW> found;
            di->EnumDevices(DI8DEVCLASS_GAMECTRL, enumCb, &found, DIEDFL_ATTACHEDONLY);
            for (auto& d : devices) d.seen = false;
            for (const auto& inst : found) {
                auto it = std::find_if(devices.begin(), devices.end(),
                                       [&](const Device& d) { return IsEqualGUID(d.guid, inst.guidInstance); });
                if (it != devices.end()) {
                    it->seen = true;
                    continue;
                }
                Device d;
                d.guid = inst.guidInstance;
                d.guidStr = guidString(inst.guidInstance);
                d.name = narrow(inst.tszProductName);
                if (FAILED(di->CreateDevice(inst.guidInstance, d.dev.GetAddressOf(), nullptr)) ||
                    FAILED(d.dev->SetDataFormat(&c_dfDIJoystick2)) ||
                    FAILED(d.dev->SetCooperativeLevel(hwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))) {
                    logWarn("No se pudo abrir {} para leer botones", d.name);
                    continue;
                }
                d.dev->Acquire();
                d.seen = true;
                logInfo("Mando detectado para el botón de recentrado: {}", d.name);
                devices.push_back(std::move(d));
            }
            std::erase_if(devices, [](const Device& d) { return !d.seen; });
            std::vector<std::string> names;
            for (const auto& d : devices) names.push_back(d.name);
            std::lock_guard lock(mtx_);
            names_ = std::move(names);
        }

        const ButtonBinding bind = binding();
        bool boundPresent = false;
        for (auto& d : devices) {
            const bool isBound = bind.valid() && d.guidStr == bind.deviceGuid;
            boundPresent |= isBound;
            d.dev->Poll();
            DIJOYSTATE2 st{};
            const HRESULT hr = d.dev->GetDeviceState(sizeof st, &st);
            if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                d.dev->Acquire();
                d.havePrev = false;
                continue;
            }
            if (FAILED(hr)) continue;
            for (int b = 0; b < 128; ++b) {
                const uint8_t cur = st.rgbButtons[b] & 0x80;
                // Solo flancos de subida, y nunca en la primera lectura (un botón ya pulsado no cuenta).
                if (d.havePrev && cur && !d.prev[b]) {
                    if (learning_) {
                        std::lock_guard lock(mtx_);
                        learned_ = ButtonBinding{d.guidStr, d.name, b};
                        learning_ = false;
                        learnedReady_ = true;
                    } else if (isBound && b == bind.button) {
                        presses_.fetch_add(1);
                    }
                }
                d.prev[b] = cur;
            }
            d.havePrev = true;
        }
        boundPresent_ = boundPresent;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    for (auto& d : devices) d.dev->Unacquire();
    devices.clear();
    di.Reset();
    DestroyWindow(hwnd);
}

}  // namespace crvr::app
