// crvr_devices — muestra en vivo, sin ponerse el visor, lo que SteamVR recibe del driver: la posición del visor (la que
// aporta la cámara al seguir la cabeza) y los mandos (pose y gatillo del mando de mano). Se conecta como aplicación de
// fondo: no abre SteamVR ni le quita el foco al juego.
//
//   crvr_devices [--seconds N] [--hz N] [--csv ruta]
//
// Poses en el espacio bruto del driver (sin la calibración sentada de SteamVR): x derecha, y arriba, z hacia atrás.
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <format>
#include <fstream>
#include <string>
#include <thread>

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

std::string prop(vr::IVRSystem* sys, uint32_t i, vr::ETrackedDeviceProperty p) {
    char b[256]{};
    sys->GetStringTrackedDeviceProperty(i, p, b, sizeof b);
    return b;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int seconds = 10, rate = 10;
    std::string csvPath;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);
        else if (a == "--hz" && i + 1 < argc) rate = std::max(1, std::stoi(argv[++i]));
        else if (a == "--csv" && i + 1 < argc) csvPath = argv[++i];
    }
    HMODULE dll = LoadLibraryW(steamVrDll().c_str());
    if (!dll) return print("ERROR: no se encontró openvr_api.dll de SteamVR"), 2;
    auto init = reinterpret_cast<InitFn>(GetProcAddress(dll, "VR_InitInternal2"));
    auto getIface = reinterpret_cast<GetIfaceFn>(GetProcAddress(dll, "VR_GetGenericInterface"));
    auto shutdown = reinterpret_cast<ShutdownFn>(GetProcAddress(dll, "VR_ShutdownInternal"));
    if (!init || !getIface || !shutdown) return print("ERROR: openvr_api.dll sin las funciones esperadas"), 2;
    vr::EVRInitError e = vr::VRInitError_None;
    init(&e, vr::VRApplication_Background, nullptr);
    if (e != vr::VRInitError_None) return print(std::format("ERROR: VR_Init falló ({}): ¿está SteamVR abierto?", static_cast<int>(e))), 3;
    auto* sys = static_cast<vr::IVRSystem*>(getIface(vr::IVRSystem_Version, &e));
    if (!sys) {
        shutdown();
        return print("ERROR: sin IVRSystem"), 3;
    }
    std::ofstream csv;
    if (!csvPath.empty()) {
        csv.open(csvPath);
        csv << "t_s,hmd_valid,hmd_x,hmd_y,hmd_z,hand_valid,hand_x,hand_y,hand_z,hand_dir_x,hand_dir_y,hand_dir_z,trigger,trigger_click\n";
    }
    const auto t0 = GetTickCount64();
    uint32_t lastCount = 0;
    while (GetTickCount64() - t0 < static_cast<uint64_t>(seconds) * 1000) {
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseRawAndUncalibrated, 0, poses, vr::k_unMaxTrackedDeviceCount);
        uint32_t count = 0;
        for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; ++i) count += sys->GetTrackedDeviceClass(i) != vr::TrackedDeviceClass_Invalid;
        if (count != lastCount) {
            lastCount = count;
            print(std::format("Dispositivos: {}", count));
            for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; ++i) {
                const auto cls = sys->GetTrackedDeviceClass(i);
                if (cls == vr::TrackedDeviceClass_Invalid) continue;
                print(std::format("  [{}] clase {} · {} · serie {} · tipo {}", i, static_cast<int>(cls),
                                  prop(sys, i, vr::Prop_ModelNumber_String), prop(sys, i, vr::Prop_SerialNumber_String),
                                  prop(sys, i, vr::Prop_ControllerType_String)));
            }
        }
        const double t = (GetTickCount64() - t0) / 1000.0;
        const auto& hm = poses[vr::k_unTrackedDeviceIndex_Hmd];
        std::string line = std::format("{:5.1f} s  visor ", t);
        double hx = 0, hy = 0, hz = 0;
        if (hm.bPoseIsValid) {
            hx = hm.mDeviceToAbsoluteTracking.m[0][3];
            hy = hm.mDeviceToAbsoluteTracking.m[1][3];
            hz = hm.mDeviceToAbsoluteTracking.m[2][3];
            line += std::format("x {:+6.1f} y {:+6.1f} z {:+6.1f} cm", hx * 100, hy * 100, hz * 100);
        } else {
            line += "sin pose";
        }
        // Mando de mano: el que tiene la serie CRVR-HAND-R.
        bool handValid = false;
        double px = 0, py = 0, pz = 0, dx = 0, dy = 0, dz = 0;
        float trig = 0;
        bool click = false;
        for (uint32_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
            if (sys->GetTrackedDeviceClass(i) != vr::TrackedDeviceClass_Controller || prop(sys, i, vr::Prop_SerialNumber_String) != "CRVR-HAND-R")
                continue;
            const auto& m = poses[i].mDeviceToAbsoluteTracking.m;
            handValid = poses[i].bPoseIsValid;
            px = m[0][3]; py = m[1][3]; pz = m[2][3];
            dx = -m[0][2]; dy = -m[1][2]; dz = -m[2][2];   // −Z del mando = hacia dónde apunta
            vr::VRControllerState_t st{};
            if (sys->GetControllerState(i, &st, sizeof st)) {
                trig = st.rAxis[1].x;
                click = (st.ulButtonPressed & vr::ButtonMaskFromId(vr::k_EButton_SteamVR_Trigger)) != 0;
            }
            line += handValid ? std::format(" · mano ({:+.2f}, {:+.2f}, {:+.2f}) m apunta ({:+.2f}, {:+.2f}, {:+.2f}) gatillo {:.2f}{}", px, py,
                                            pz, dx, dy, dz, trig, click ? " CLIC" : "")
                              : " · mano: sin pose";
        }
        print(line);
        if (csv) {
            csv << std::format("{:.3f},{},{:.4f},{:.4f},{:.4f},{},{:.4f},{:.4f},{:.4f},{:.3f},{:.3f},{:.3f},{:.3f},{}\n", t, hm.bPoseIsValid ? 1 : 0,
                               hx, hy, hz, handValid ? 1 : 0, px, py, pz, dx, dy, dz, trig, click ? 1 : 0);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1000 / rate));
    }
    shutdown();
    return 0;
}
