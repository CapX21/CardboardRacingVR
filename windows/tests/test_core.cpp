#include <doctest.h>

#include <cmath>
#include <filesystem>

#include "crvr/common/adb.h"
#include "crvr/common/paths.h"
#include "crvr/common/quat.h"
#include "crvr/common/stats.h"
#include "crvr/host/clock_sync.h"
#include "crvr/host/pairing_store.h"
#include "crvr/host/tracking_stats.h"

using namespace crvr;

TEST_CASE("Euler YXZ: ida y vuelta y convenciones de signo de OpenVR") {
    for (float yaw : {-150.0f, -45.0f, 0.0f, 30.0f, 170.0f}) {
        for (float pitch : {-60.0f, 0.0f, 25.0f, 80.0f}) {
            for (float roll : {-40.0f, 0.0f, 15.0f}) {
                const EulerYXZ e{yaw * kDegToRad, pitch * kDegToRad, roll * kDegToRad};
                const auto back = toEulerYXZ(fromEulerYXZ(e));
                CHECK(back.yaw == doctest::Approx(e.yaw).epsilon(1e-4));
                CHECK(back.pitch == doctest::Approx(e.pitch).epsilon(1e-4));
                CHECK(back.roll == doctest::Approx(e.roll).epsilon(1e-4));
            }
        }
    }
    const Vec3 forward{0, 0, -1};
    // yaw positivo: mirar a la izquierda (−X)
    const auto left = Quat::fromAxisAngle({0, 1, 0}, 90 * kDegToRad).rotate(forward);
    CHECK(left.x == doctest::Approx(-1.0f).epsilon(1e-5));
    // pitch positivo: mirar arriba (+Y)
    const auto up = Quat::fromAxisAngle({1, 0, 0}, 90 * kDegToRad).rotate(forward);
    CHECK(up.y == doctest::Approx(1.0f).epsilon(1e-5));
    CHECK(angleBetween(Quat{}, Quat::fromAxisAngle({0, 1, 0}, 0.5f)) == doctest::Approx(0.5f).epsilon(1e-4));
}

TEST_CASE("ClockSync recupera un desfase conocido y elige la muestra de menor RTT") {
    host::ClockSync cs;
    const int64_t offset = 5'000'000'000;  // teléfono 5 s por delante
    uint64_t pc = 1'000'000'000;
    // RTT variable; la mejor muestra (RTT 0,4 ms simétrico) debe dominar.
    const int64_t rtts[] = {3'000'000, 400'000, 2'000'000, 1'500'000};
    for (int64_t rtt : rtts) {
        const uint64_t t0 = pc;
        const uint64_t t1 = static_cast<uint64_t>(static_cast<int64_t>(t0 + rtt / 2) + offset);
        const uint64_t t2 = t1 + 50'000;  // 50 µs de proceso en el teléfono
        const uint64_t t3 = t0 + static_cast<uint64_t>(rtt) + 50'000;
        CHECK(cs.addSample(t0, t1, t2, t3));
        pc += 100'000'000;
    }
    const auto st = cs.state();
    CHECK(st.valid);
    CHECK(st.bestRttNs == 400'000);
    CHECK(std::llabs(st.offsetNs - offset) < 1'000);
    CHECK(cs.phoneToPc(static_cast<uint64_t>(offset) + 42) == 42);
    // Muestra incoherente (RTT negativo)
    CHECK_FALSE(cs.addSample(100, 0, 1'000'000, 200));
}

TEST_CASE("RollingSamples calcula percentiles") {
    RollingSamples r(100);
    for (int i = 1; i <= 100; ++i) r.add(static_cast<float>(i));
    const auto s = r.summary();
    CHECK(s.count == 100);
    CHECK(s.mean == doctest::Approx(50.5f));
    CHECK(s.p50 == doctest::Approx(51.0f).epsilon(0.02));
    CHECK(s.p95 == doctest::Approx(95.0f).epsilon(0.02));
    CHECK(s.max == doctest::Approx(100.0f));
}

TEST_CASE("TrackingStats cuenta pérdidas por huecos de secuencia") {
    host::TrackingStats ts;
    uint64_t t = 1'000'000'000;
    for (uint32_t seq : {0u, 1u, 2u, 5u, 6u, 4u}) {  // faltan 3 y 4; luego llega el 4 tarde
        ts.onPacket(seq, true, t, t, 2.0);
        t += 2'500'000;
    }
    const auto s = ts.snapshot();
    CHECK(s.packets == 6);
    CHECK(s.lost == 2);
    CHECK(s.outOfOrder == 1);
    CHECK(s.latencyMs.p50 == doctest::Approx(2.0f));
}

TEST_CASE("AdbClient interpreta la salida de 'adb devices -l'") {
    const std::string out =
        "List of devices attached\r\n"
        "R5CX00TEST0            device product:e1qsqw model:SM_S921U device:e1q transport_id:2\r\n"
        "emulator-5554          unauthorized transport_id:3\r\n\r\n";
    const auto d = AdbClient::parseDevices(out);
    REQUIRE(d.size() == 2);
    CHECK(d[0].serial == "R5CX00TEST0");
    CHECK(d[0].state == "device");
    CHECK(d[0].model == "SM_S921U");
    CHECK(d[0].device == "e1q");
    CHECK(d[1].state == "unauthorized");
}

TEST_CASE("KeyValueFile y PairingStore persisten en disco") {
    const auto dir = std::filesystem::temp_directory_path() / "crvr_tests";
    std::filesystem::create_directories(dir);
    {
        KeyValueFile kv(dir / "s.ini");
        kv.set("a", "hola");
        kv.setNumber("b", 1.5);
        kv.setBool("c", true);
        kv.save();
        KeyValueFile kv2(dir / "s.ini");
        kv2.load();
        CHECK(kv2.get("a") == "hola");
        CHECK(kv2.getNumber("b", 0) == doctest::Approx(1.5));
        CHECK(kv2.getBool("c", false));
    }
    {
        const auto file = dir / "pair.txt";
        std::filesystem::remove(file);
        const auto dev = randomId128(), tok = randomId128();
        host::PairingStore ps(file);
        CHECK_FALSE(ps.isTrusted(dev, tok));
        ps.add(dev, tok);
        host::PairingStore ps2(file);
        CHECK(ps2.isTrusted(dev, tok));
        CHECK_FALSE(ps2.isTrusted(dev, randomId128()));
        CHECK_FALSE(ps2.isTrusted(dev, {}));
    }
    uint8_t buf[4];
    CHECK(fromHex(toHex(reinterpret_cast<const uint8_t*>("\x01\xab\xff\x00"), 4), buf, 4));
    CHECK(buf[1] == 0xab);
}
