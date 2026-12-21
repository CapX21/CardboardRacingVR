// crvr_fakehost — simula la app del PC y un teléfono quieto para probar el driver de SteamVR sin teléfono: publica por
// IPC la configuración del visor y poses fijas (mirando al frente) a 250 Hz, como haría CardboardRacingVR.exe.
// Puede simular recentrados (la misma marca que manda el teléfono al recentrar).
//
//   crvr_fakehost [--seconds N] [--eye WxH] [--fps N] [--recenter-at S]...
//
//   --eye WxH   resolución recomendada por ojo (por defecto 1280x1440; la app real usa p. ej. 1920x2160)
//   --fps N     frecuencia del visor (por defecto 72)
//
// La app de escritorio debe estar cerrada: crea la misma memoria compartida.
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <format>
#include <string>
#include <thread>
#include <vector>

#include "crvr/common/clock.h"
#include "crvr/common/ipc.h"
#include "crvr/host/driver_bridge.h"
#include "crvr/protocol.h"
#include "crvr/video/gpu_device.h"

namespace {
void print(const std::string& s) {
    std::fputs((s + "\n").c_str(), stdout);
    std::fflush(stdout);
}
}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int seconds = 120;
    std::vector<double> recenters;
    crvr::ipc::Config c;   // valores por defecto: 1280×1440 por ojo, 72 Hz, 90° de campo
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);
        else if (a == "--recenter-at" && i + 1 < argc) recenters.push_back(std::stod(argv[++i]));
        else if (a == "--fps" && i + 1 < argc) c.fps = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--eye" && i + 1 < argc) {
            const std::string v = argv[++i];
            const size_t x = v.find('x');
            if (x != std::string::npos) {
                c.eyeWidth = static_cast<uint32_t>(std::stoul(v.substr(0, x)));
                c.eyeHeight = static_cast<uint32_t>(std::stoul(v.substr(x + 1)));
            }
        }
    }
    crvr::host::DriverBridge bridge;
    std::string err;
    if (!bridge.start(&err)) return print("ERROR: IPC: " + err + " (¿está abierta la app de escritorio?)"), 2;
    if (auto g = crvr::video::createNvidiaDevice(nullptr))
        c.adapterLuid = (static_cast<uint64_t>(static_cast<uint32_t>(g->luid.HighPart)) << 32) | g->luid.LowPart;
    bridge.setConfig(c);
    bridge.setPhoneConnected(true);
    print(std::format("Host simulado: IPC publicado ({}x{} por ojo @ {} Hz). Abre SteamVR.", c.eyeWidth, c.eyeHeight, c.fps));

    const uint64_t t0 = crvr::nowNs();
    size_t nextRecenter = 0;
    uint64_t lastStatus = 0;
    bool driverSeen = false;
    while (crvr::nowNs() - t0 < static_cast<uint64_t>(seconds) * 1'000'000'000ull) {
        const uint64_t now = crvr::nowNs();
        const double t = (now - t0) * 1e-9;
        crvr::proto::Tracking tr;
        tr.sampleTimeNs = now;
        tr.sampleRateHz = 250;
        if (nextRecenter < recenters.size() && t >= recenters[nextRecenter]) {
            tr.flags |= crvr::proto::kTrackingRecentered;
            print(std::format("{:6.1f} s  recentrado simulado", t));
            ++nextRecenter;
        }
        bridge.publishPose(tr, now);
        const auto st = bridge.status();
        if (st.driverLoaded != driverSeen || now - lastStatus > 10'000'000'000ull) {
            driverSeen = st.driverLoaded;
            lastStatus = now;
            print(std::format("{:6.1f} s  driver {} · {} poses entregadas", t, st.driverLoaded ? "cargado" : "sin cargar", st.poseUpdates));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
    bridge.stop();
    return 0;
}
