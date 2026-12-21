// crvr_frametiming — monitor de rendimiento de SteamVR (Fase 6). Se conecta como aplicación de fondo (no dibuja nada,
// no interfiere con el juego) y lee del compositor los tiempos de cada frame de la aplicación que tiene el foco:
// GPU del juego, intervalo entre frames, frames repetidos/descartados y reproyección. Además imprime lo que el juego
// recibe de nuestro HMD (resolución recomendada, FOV por ojo, IPD) para verificar escala y campo de visión.
//
//   crvr_frametiming [--seconds N] [--wait-app S] [--no-home] [--warmup S] [--csv ruta]
//
//   --seconds N   duración de la medición (por defecto 60)
//   --wait-app S  espera hasta S segundos a que haya una aplicación de escena con foco (por defecto 0 = no esperar)
//   --no-home     al esperar, no cuenta SteamVR Home (steamtours.exe), que SteamVR abre solo al arrancar: así se mide el
//                 juego que abras después y no la casa de SteamVR
//   --warmup S    descarta los primeros S segundos tras detectar la aplicación (carga del circuito, etc.)
//   --csv ruta    vuelca cada frame a un CSV
//
// openvr_api.dll se carga en tiempo de ejecución desde la instalación de SteamVR (no se redistribuye).
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <string>
#include <thread>
#include <vector>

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

std::string processName(uint32_t pid) {
    if (!pid) return "(ninguna)";
    std::string name = "pid " + std::to_string(pid);
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        char buf[MAX_PATH]{};
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameA(h, 0, buf, &n)) {
            std::string full(buf, n);
            name = full.substr(full.find_last_of("\\/") + 1) + " (pid " + std::to_string(pid) + ")";
        }
        CloseHandle(h);
    }
    return name;
}

double pct(std::vector<float> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t i = std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size() - 1) + 0.5));
    return v[i];
}

double deg(double t) { return std::atan(t) * 180.0 / 3.14159265358979; }

struct Window {
    std::vector<float> appGpu, compGpu, interval, idle;
    uint32_t frames = 0, presents = 0, repeated = 0, dropped = 0, mispresented = 0, reprojected = 0;
    void add(const vr::Compositor_FrameTiming& t) {
        ++frames;
        presents += t.m_nNumFramePresents;
        if (t.m_nNumFramePresents > 1) ++repeated;
        dropped += t.m_nNumDroppedFrames;
        mispresented += t.m_nNumMisPresented;
        if (t.m_nReprojectionFlags & (vr::VRCompositor_ReprojectionAsync | vr::VRCompositor_ReprojectionMotion)) ++reprojected;
        appGpu.push_back(t.m_flPreSubmitGpuMs);
        compGpu.push_back(t.m_flCompositorRenderGpuMs);
        interval.push_back(t.m_flClientFrameIntervalMs);
        idle.push_back(t.m_flCompositorIdleCpuMs);
    }
    std::string line(double seconds) const {
        return std::format("frames app {:5.1f}/s  presentaciones {:5.1f}/s  repetidos {:3}  descartados {:3}  "
                           "GPU juego p50 {:5.2f} p95 {:5.2f} ms  GPU compositor p50 {:4.2f} ms  intervalo p50 {:5.2f} p95 {:5.2f} ms",
                           frames / seconds, presents / seconds, repeated, dropped, pct(appGpu, 0.5), pct(appGpu, 0.95),
                           pct(compGpu, 0.5), pct(interval, 0.5), pct(interval, 0.95));
    }
};

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int seconds = 60, waitApp = 0, warmup = 0;
    bool noHome = false;
    std::string csvPath;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);
        else if (a == "--wait-app" && i + 1 < argc) waitApp = std::stoi(argv[++i]);
        else if (a == "--warmup" && i + 1 < argc) warmup = std::stoi(argv[++i]);
        else if (a == "--no-home") noHome = true;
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
    if (e != vr::VRInitError_None) return print(std::format("ERROR: VR_Init (fondo) = {} (¿SteamVR abierto?)", static_cast<int>(e))), 3;
    auto* sys = static_cast<vr::IVRSystem*>(getIface(vr::IVRSystem_Version, &e));
    auto* comp = static_cast<vr::IVRCompositor*>(getIface(vr::IVRCompositor_Version, &e));
    if (!sys || !comp) {
        shutdown();
        return print("ERROR: sin IVRSystem/IVRCompositor"), 3;
    }

    // --- Lo que ve el juego ---
    uint32_t rw = 0, rh = 0;
    sys->GetRecommendedRenderTargetSize(&rw, &rh);
    const float hz = sys->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_DisplayFrequency_Float);
    const float ipd = sys->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_UserIpdMeters_Float);
    const bool prox = sys->GetBoolTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_ContainsProximitySensor_Bool);
    print(std::format("HMD: render recomendado {}x{} por ojo @ {:.0f} Hz, IPD {:.1f} mm, sensor de proximidad {}", rw, rh, hz,
                      ipd * 1000, prox ? "sí" : "no"));
    for (int eye = 0; eye < 2; ++eye) {
        float l, r, t, b;
        sys->GetProjectionRaw(static_cast<vr::EVREye>(eye), &l, &r, &t, &b);
        const vr::HmdMatrix34_t m = sys->GetEyeToHeadTransform(static_cast<vr::EVREye>(eye));
        print(std::format("  ojo {}: FOV horizontal {:.1f}° (izq {:.1f}°, der {:.1f}°), vertical {:.1f}° (arriba {:.1f}°, abajo {:.1f}°), "
                          "ojo→cabeza x {:+.1f} mm",
                          eye == 0 ? "izquierdo" : "derecho", deg(-l) + deg(r), deg(-l), deg(r), deg(-t) + deg(b), deg(-t), deg(b),
                          m.m[0][3] * 1000));
    }

    // --- Espera a la aplicación ---
    auto focus = [&] {
        const uint32_t p = comp->GetCurrentSceneFocusProcess();
        return noHome && processName(p).starts_with("steamtours.exe") ? 0u : p;
    };
    uint32_t pid = focus();
    for (int i = 0; !pid && i < waitApp * 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        pid = focus();
    }
    print("Aplicación con foco: " + processName(pid));
    auto fadeLine = [&] {
        const vr::HmdColor_t f = comp->GetCurrentFadeColor(false);
        const vr::HmdColor_t fb = comp->GetCurrentFadeColor(true);
        auto* ov = static_cast<vr::IVROverlay*>(getIface(vr::IVROverlay_Version, &e));
        return std::format("fundido app rgba ({:.2f}, {:.2f}, {:.2f}, {:.2f}) fondo a {:.2f}, cuadrícula {:.2f}, dashboard {}, "
                           "pausa {}, actividad {}, foco de entrada {}",
                           f.r, f.g, f.b, f.a, fb.a, comp->GetCurrentGridAlpha(), ov && ov->IsDashboardVisible() ? "visible" : "oculto",
                           sys->ShouldApplicationPause() ? "sí" : "no",
                           static_cast<int>(sys->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd)),
                           sys->IsInputAvailable() ? "app" : "otro proceso");
    };
    print("Compositor: " + fadeLine());
    {
        auto poseLine = [&](vr::ETrackingUniverseOrigin u, const char* name) {
            vr::TrackedDevicePose_t p{};
            sys->GetDeviceToAbsoluteTrackingPose(u, 0, &p, 1);
            const auto& m = p.mDeviceToAbsoluteTracking.m;
            print(std::format("  pose HMD ({}): válida {}, resultado {}, posición ({:+.3f}, {:+.3f}, {:+.3f}) m", name,
                              p.bPoseIsValid ? "sí" : "no", static_cast<int>(p.eTrackingResult), m[0][3], m[1][3], m[2][3]));
        };
        poseLine(vr::TrackingUniverseSeated, "sentado");
        poseLine(vr::TrackingUniverseStanding, "de pie");
        poseLine(vr::TrackingUniverseRawAndUncalibrated, "bruto");
        const vr::HmdMatrix34_t z = sys->GetSeatedZeroPoseToStandingAbsoluteTrackingPose();
        print(std::format("  origen sentado → de pie: ({:+.3f}, {:+.3f}, {:+.3f}) m", z.m[0][3], z.m[1][3], z.m[2][3]));
        if (auto* ch = static_cast<vr::IVRChaperone*>(getIface(vr::IVRChaperone_Version, &e)))
            print(std::format("  estado del chaperone: {}", static_cast<int>(ch->GetCalibrationState())));
    }
    if (warmup > 0) {
        print(std::format("Calentamiento: {} s", warmup));
        std::this_thread::sleep_for(std::chrono::seconds(warmup));
    }

    FILE* csv = nullptr;
    if (!csvPath.empty() && fopen_s(&csv, csvPath.c_str(), "w") == 0 && csv)
        std::fputs("frame,t_s,presents,mispresented,dropped,reproj_flags,app_gpu_ms,total_gpu_ms,comp_gpu_ms,comp_cpu_ms,"
                   "comp_idle_ms,interval_ms,submit_ms,new_frame_ready_ms,vsyncs_ready,vsyncs_first_view\n", csv);

    std::vector<vr::Compositor_FrameTiming> buf(256);
    uint32_t lastIndex = 0;
    bool haveLast = false;
    Window total, sec;
    const auto t0 = std::chrono::steady_clock::now();
    auto tSec = t0;
    while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(seconds)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        for (auto& t : buf) t.m_nSize = sizeof(vr::Compositor_FrameTiming);
        const uint32_t n = comp->GetFrameTimings(buf.data(), static_cast<uint32_t>(buf.size()));
        // Se dejan sin consumir los 2 más recientes: su número de presentaciones aún puede cambiar.
        for (uint32_t i = 0; i + 2 < n; ++i) {
            const auto& t = buf[i];
            if (haveLast && t.m_nFrameIndex <= lastIndex) continue;
            lastIndex = t.m_nFrameIndex;
            haveLast = true;
            total.add(t);
            sec.add(t);
            if (csv)
                std::fprintf(csv, "%u,%.6f,%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u\n", t.m_nFrameIndex,
                             t.m_flSystemTimeInSeconds, t.m_nNumFramePresents, t.m_nNumMisPresented, t.m_nNumDroppedFrames,
                             t.m_nReprojectionFlags, t.m_flPreSubmitGpuMs, t.m_flTotalRenderGpuMs, t.m_flCompositorRenderGpuMs,
                             t.m_flCompositorRenderCpuMs, t.m_flCompositorIdleCpuMs, t.m_flClientFrameIntervalMs, t.m_flSubmitFrameMs,
                             t.m_flNewFrameReadyMs, t.m_nNumVSyncsReadyForUse, t.m_nNumVSyncsToFirstView);
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - tSec >= std::chrono::seconds(5)) {
            const double s = std::chrono::duration<double>(now - tSec).count();
            print(std::format("[{:4.0f} s] {}", std::chrono::duration<double>(now - t0).count(), sec.line(s)));
            print("         " + fadeLine());
            sec = Window{};
            tSec = now;
        }
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    print(std::format("TOTAL {:.0f} s: {}", s, total.line(s)));
    print(std::format("  frames {} | repetidos {} ({:.1f} %) | descartados {} | mal presentados {} | con reproyección {} | "
                      "GPU juego p99 {:.2f} ms | intervalo p99 {:.2f} ms | margen del compositor p50 {:.2f} ms",
                      total.frames, total.repeated, total.frames ? 100.0 * total.repeated / total.frames : 0.0, total.dropped,
                      total.mispresented, total.reprojected, pct(total.appGpu, 0.99), pct(total.interval, 0.99),
                      pct(total.idle, 0.5)));

    vr::Compositor_CumulativeStats cs{};
    comp->GetCumulativeStats(&cs, sizeof cs);
    print(std::format("Acumulado del compositor ({}): presentaciones {}, descartados {}, reproyectados {}, tiempo agotado {}",
                      processName(cs.m_nPid), cs.m_nNumFramePresents, cs.m_nNumDroppedFrames, cs.m_nNumReprojectedFrames,
                      cs.m_nNumFramePresentsTimedOut));
    if (csv) std::fclose(csv);
    shutdown();
    return 0;
}
