// crvr_vrtest — aplicación VR mínima (equivalente a "hellovr" del SDK) para probar la Fase 5 de punta a punta sin un
// juego: se conecta a SteamVR como aplicación de escena, dibuja el patrón de prueba estéreo con la pose y el FOV que da
// SteamVR y lo envía al compositor. Así el teléfono muestra exactamente lo que vería con un juego.
//
//   crvr_vrtest [--seconds N]
//
// openvr_api.dll se carga en tiempo de ejecución desde la instalación de SteamVR (no se redistribuye).
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <format>
#include <string>

#include "crvr/common/clock.h"
#include "crvr/video/gpu_device.h"
#include "crvr/video/test_pattern.h"
#include "openvr.h"

namespace {

using InitFn = uint32_t(__cdecl*)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
using GetIfaceFn = void*(__cdecl*)(const char*, vr::EVRInitError*);
using ShutdownFn = void(__cdecl*)();

void print(const std::string& s) {
    std::fputs((s + "\n").c_str(), stdout);
    std::fflush(stdout);
}

std::wstring steamVrDll() {
    wchar_t buf[MAX_PATH]{};
    DWORD size = sizeof buf;
    std::wstring steam = L"C:\\Program Files (x86)\\Steam";
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
        steam = buf;
    return steam + L"\\steamapps\\common\\SteamVR\\bin\\win64\\openvr_api.dll";
}

void matToQuat(const vr::HmdMatrix34_t& m, float out[4]) {
    const float t = m.m[0][0] + m.m[1][1] + m.m[2][2];
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2;
        out[3] = 0.25f * s; out[0] = (m.m[2][1] - m.m[1][2]) / s; out[1] = (m.m[0][2] - m.m[2][0]) / s; out[2] = (m.m[1][0] - m.m[0][1]) / s;
    } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2;
        out[3] = (m.m[2][1] - m.m[1][2]) / s; out[0] = 0.25f * s; out[1] = (m.m[0][1] + m.m[1][0]) / s; out[2] = (m.m[0][2] + m.m[2][0]) / s;
    } else if (m.m[1][1] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2;
        out[3] = (m.m[0][2] - m.m[2][0]) / s; out[0] = (m.m[0][1] + m.m[1][0]) / s; out[1] = 0.25f * s; out[2] = (m.m[1][2] + m.m[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2;
        out[3] = (m.m[1][0] - m.m[0][1]) / s; out[0] = (m.m[0][2] + m.m[2][0]) / s; out[1] = (m.m[1][2] + m.m[2][1]) / s; out[2] = 0.25f * s;
    }
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int seconds = 30;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);

    HMODULE dll = LoadLibraryW(steamVrDll().c_str());
    if (!dll) return print("ERROR: no se encontró openvr_api.dll de SteamVR"), 2;
    auto init = reinterpret_cast<InitFn>(GetProcAddress(dll, "VR_InitInternal2"));
    auto getIface = reinterpret_cast<GetIfaceFn>(GetProcAddress(dll, "VR_GetGenericInterface"));
    auto shutdown = reinterpret_cast<ShutdownFn>(GetProcAddress(dll, "VR_ShutdownInternal"));
    if (!init || !getIface || !shutdown) return print("ERROR: openvr_api.dll sin las funciones esperadas"), 2;

    vr::EVRInitError e = vr::VRInitError_None;
    init(&e, vr::VRApplication_Scene, nullptr);
    if (e != vr::VRInitError_None) return print(std::format("ERROR: VR_Init falló ({})", static_cast<int>(e))), 3;
    auto* sys = static_cast<vr::IVRSystem*>(getIface(vr::IVRSystem_Version, &e));
    auto* comp = static_cast<vr::IVRCompositor*>(getIface(vr::IVRCompositor_Version, &e));
    if (!sys || !comp) {
        shutdown();
        return print("ERROR: sin IVRSystem/IVRCompositor"), 3;
    }
    auto* ov = static_cast<vr::IVROverlay*>(getIface(vr::IVROverlay_Version, &e));
    char model[128]{};
    sys->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_ModelNumber_String, model, sizeof model);
    uint32_t w = 0, h = 0;
    sys->GetRecommendedRenderTargetSize(&w, &h);
    float raw[2][4];
    for (int eye = 0; eye < 2; ++eye)
        sys->GetProjectionRaw(static_cast<vr::EVREye>(eye), &raw[eye][0], &raw[eye][1], &raw[eye][2], &raw[eye][3]);
    print(std::format("Visor: {} · {}x{} por ojo · FOV ojo izq. tan(izq {:.3f}, der {:.3f}, arriba {:.3f}, abajo {:.3f})", model, w, h,
                      -raw[0][0], raw[0][1], -raw[0][2], raw[0][3]));

    std::string err;
    auto gpu = crvr::video::createNvidiaDevice(&err);
    if (!gpu) return print("ERROR: " + err), 4;
    crvr::video::TestPattern pattern;
    if (!pattern.init(gpu->device.Get(), w * 2, h, &err)) return print("ERROR: " + err), 4;

    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
    const uint64_t end = crvr::nowNs() + static_cast<uint64_t>(seconds) * 1'000'000'000ull;
    uint32_t frames = 0, submitErrors = 0;
    uint64_t windowStart = crvr::nowNs();
    uint32_t windowFrames = 0;
    while (crvr::nowNs() < end) {
        comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
        crvr::video::PatternParams pp;
        pp.frameIndex = frames;
        if (poses[0].bPoseIsValid) {
            float q[4];
            matToQuat(poses[0].mDeviceToAbsoluteTracking, q);
            pp.orientation = {q[0], q[1], q[2], q[3]};
        }
        pp.tanLeftEye = {-raw[0][0], raw[0][1], -raw[0][2], raw[0][3]};
        pp.tanRightEye = {-raw[1][0], raw[1][1], -raw[1][2], raw[1][3]};
        ID3D11Texture2D* tex = pattern.render(gpu->context.Get(), pp);
        vr::Texture_t t{tex, vr::TextureType_DirectX, vr::ColorSpace_Gamma};
        vr::VRTextureBounds_t left{0.0f, 0.0f, 0.5f, 1.0f}, right{0.5f, 0.0f, 1.0f, 1.0f};
        if (comp->Submit(vr::Eye_Left, &t, &left) != vr::VRCompositorError_None) ++submitErrors;
        if (comp->Submit(vr::Eye_Right, &t, &right) != vr::VRCompositorError_None) ++submitErrors;
        ++frames;
        ++windowFrames;
        const uint64_t now = crvr::nowNs();
        if (now - windowStart >= 2'000'000'000ull) {
            const vr::HmdColor_t fade = comp->GetCurrentFadeColor(false);
            const bool dash = ov && ov->IsDashboardVisible();
            print(std::format("{:.1f} fps · frames {} · errores de Submit {} · fundido ({:.2f},{:.2f},{:.2f},{:.2f}) · rejilla {:.2f} · "
                              "dashboard {} · puede renderizar {}",
                              windowFrames / ((now - windowStart) / 1e9), frames, submitErrors, fade.r, fade.g, fade.b, fade.a,
                              comp->GetCurrentGridAlpha(), dash ? "visible" : "oculto", sys->ShouldApplicationPause() ? "no (pausa)" : "sí"));
            windowStart = now;
            windowFrames = 0;
        }
    }
    shutdown();
    print(std::format("Fin: {} frames enviados a SteamVR, {} errores de Submit", frames, submitErrors));
    return submitErrors == 0 && frames > 0 ? 0 : 5;
}
