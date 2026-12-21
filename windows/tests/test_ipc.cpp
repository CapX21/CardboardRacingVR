// Fase 5: IPC host ↔ driver (memoria compartida, seqlock y eventos) dentro de un mismo proceso.
#include <doctest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "crvr/common/ipc.h"
#include "crvr/host/driver_bridge.h"

using namespace crvr;

TEST_CASE("IPC: el driver abre lo que crea el host, lee config y poses coherentes y recibe el evento de pose") {
    ipc::Mapping driverSide;
    std::string err;
    // Si SteamVR (con el driver cargado) o el host están abiertos, la memoria ya existe y su hilo de poses compite por
    // el evento: esas comprobaciones se omiten.
    const bool othersAttached = driverSide.open(&err);
    driverSide.close();

    host::DriverBridge bridge;
    REQUIRE_MESSAGE(bridge.start(&err), err);
    REQUIRE_MESSAGE(driverSide.open(&err), err);

    ipc::Config c;
    c.eyeWidth = 1280;
    c.eyeHeight = 1440;
    c.fps = 90;
    c.tan[1][2] = 1.25f;
    bridge.setConfig(c);
    ipc::Config rc;
    REQUIRE(ipc::seqRead(driverSide->configSeq, driverSide->config, rc));
    CHECK(rc.eyeWidth == 1280);
    CHECK(rc.fps == 90);
    CHECK(rc.tan[1][2] == doctest::Approx(1.25f));

    // Escritor y lector concurrentes: el lector nunca ve una pose a medias (q y la hora se escriben juntos).
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (uint32_t i = 1; !stop; ++i) {
            proto::Tracking t;
            const float v = static_cast<float>(i);
            t.orientation = {v, v, v, v};
            t.sampleTimeNs = i;
            bridge.publishPose(t, i);
        }
    });
    int reads = 0, torn = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < until) {
        ipc::Pose p;
        if (!ipc::seqRead(driverSide->poseSeq, driverSide->pose, p) || !p.valid) continue;
        ++reads;
        const float v = static_cast<float>(p.samplePhoneNs);
        if (p.q[0] != v || p.q[1] != v || p.q[2] != v || p.q[3] != v || p.samplePcNs != p.samplePhoneNs) ++torn;
    }
    stop = true;
    writer.join();
    CHECK(reads > 1000);
    CHECK(torn == 0);
    if (!othersAttached) {
        bridge.publishPose(proto::Tracking{}, 0);
        CHECK(WaitForSingleObject(driverSide.poseEvent(), 100) == WAIT_OBJECT_0);
    }

    // Estado del driver visto desde el host.
    driverSide->driverPid = 1234;
    driverSide->driverHeartbeatNs = 0;
    CHECK_FALSE(bridge.status().driverLoaded);  // sin latido reciente
    bridge.stop();
}
