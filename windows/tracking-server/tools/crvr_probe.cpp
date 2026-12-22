// crvr_probe — servidor de tracking (y vídeo de prueba) en consola para mediciones sin interfaz gráfica.
//
//   crvr_probe [--mode usb|wifi] [--seconds N] [--csv ruta.csv] [--no-adb] [--auto-pair] [--start-app]
//              [--video ANCHOxALTO@FPS] [--codec hevc|h264] [--bitrate KBPS] [--preset 1-7] [--no-world-lock]
//              [--desktop|--fixed|--ar [--curvature 0-1] [--screen-deg 20-150] [--distance 0.6-4]]
//
// En modo USB prepara "adb reverse" para los puertos del protocolo. Imprime cada segundo el estado,
// la tasa de tracking, la latencia teléfono→PC y la orientación. Con --video, además genera el patrón de prueba
// estéreo, lo codifica con NVENC y lo envía al teléfono, e imprime las latencias medidas en el PC y en el teléfono.
// Código de salida 0 si llegó tracking (y, con --video, si el teléfono decodificó frames).
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <optional>
#include <vector>
#include <string>
#include <thread>

#include "crvr/common/adb.h"
#include "crvr/common/clock.h"
#include "crvr/common/log.h"
#include "crvr/common/paths.h"
#include "crvr/common/quat.h"
#include "crvr/host/driver_bridge.h"
#include "crvr/host/host_identity.h"
#include "crvr/video/gpu_device.h"
#include "crvr/host/host_server.h"
#include "crvr/host/viewer_fov.h"
#include "crvr/video/video_streamer.h"

using namespace crvr;

namespace {

std::atomic<bool> g_stop{false};

BOOL WINAPI onCtrl(DWORD) {
    g_stop = true;
    return TRUE;
}

void print(const std::string& s) {
    std::fputs(s.c_str(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

bool setupAdbReverse(bool startApp) {
    const auto adbPath = AdbClient::find();
    if (!adbPath) {
        print("ERROR: no se encontró adb.exe");
        return false;
    }
    AdbClient adb(*adbPath);
    std::string err;
    const auto devices = adb.devices(&err);
    const AdbDevice* dev = nullptr;
    for (const auto& d : devices) {
        if (d.state == "device") {
            dev = &d;
            break;
        }
    }
    if (!dev) {
        print(devices.empty() ? "ERROR: adb no ve ningún teléfono" : "ERROR: el teléfono no está autorizado (acepta la depuración USB)");
        return false;
    }
    for (uint16_t port : {proto::kPortControl, proto::kPortTracking, proto::kPortVideo}) {
        if (!adb.reverse(dev->serial, port, port, &err)) {
            print(std::format("ERROR: adb reverse tcp:{} falló: {}", port, err));
            return false;
        }
    }
    print(std::format("adb: {} ({}) — reverse tcp:{} tcp:{} tcp:{} OK", dev->model, dev->serial, proto::kPortControl,
                      proto::kPortTracking, proto::kPortVideo));
    if (startApp) {
        if (adb.startActivity(dev->serial, "com.cardboardracing.vr/.MainActivity", &err)) print("App del teléfono lanzada");
        else print("AVISO: no se pudo lanzar la app del teléfono: " + err);
    }
    return true;
}

double phoneParam(const host::HostSnapshot& s, const char* key, double def = -1) {
    for (const auto& p : s.phoneParams)
        if (p.key == key && p.valueType == proto::SetParam::ValueType::Number) return p.number;
    return def;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(onCtrl, TRUE);

    host::LinkMode mode = host::LinkMode::Usb;
    int seconds = 30;
    std::string csv;
    bool useAdb = true, autoPair = false, startApp = false;
    uint16_t portBase = 0;
    std::vector<proto::SetParam> params;  // --set clave=valor: se envían al teléfono al conectar
    std::vector<std::pair<int, proto::SetParam>> timed;  // --at N clave=número: se envía a los N s de empezar a medir
    bool video = false;
    video::StreamSettings vs;
    int pressAtSecond = 0;   // --system-button-at N: pulsa el botón de sistema del mando virtual a los N s
    bool pressed = false;
    bool steamvr = false;    // --steamvr: el vídeo sale del driver de SteamVR (IPC) en vez del patrón
    bool desktopMode = false;  // --desktop: la pantalla del PC en una pantalla virtual curva
    video::DesktopSettings ds;
    std::optional<float> optCurvature, optWidthDeg, optDistance;  // por defecto, los de cada modo (defaultGeometry)
    uint32_t dropEvery = 0;  // --drop-every N: simula la pérdida de un frame P de cada N (prueba de recuperación)
    std::atomic<uint64_t> simulatedDrops{0};
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--video" && i + 1 < argc) {
            unsigned w = 0, h = 0, f = 0;
            if (sscanf_s(argv[++i], "%ux%u@%u", &w, &h, &f) != 3) return print("--video requiere ANCHOxALTO@FPS"), 1;
            video = true;
            vs.encoder.width = w;
            vs.encoder.height = h;
            vs.encoder.fps = f;
        } else if (a == "--codec" && i + 1 < argc) {
            vs.encoder.codec = std::string(argv[++i]) == "h264" ? proto::Codec::H264 : proto::Codec::Hevc;
        } else if (a == "--bitrate" && i + 1 < argc) {
            vs.encoder.bitrateKbps = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (a == "--preset" && i + 1 < argc) {
            vs.encoder.preset = std::stoi(argv[++i]);
        } else if (a == "--no-world-lock") {
            vs.worldLocked = false;
        } else if (a == "--desktop") {
            desktopMode = true;
        } else if (a == "--ar") {
            desktopMode = true;
            vs.desktopMode = video::DesktopMode::Ar;  // el teléfono compone la realidad aumentada; usar con --video 1920x1200@72
        } else if (a == "--fixed") {
            desktopMode = true;
            vs.desktopMode = video::DesktopMode::Fixed;  // pantalla fija delante (visor de dron); también la dibuja el teléfono
        } else if (a == "--no-head-mouse") {
            ds.headMouse = false;
        } else if (a == "--curvature" && i + 1 < argc) {
            optCurvature = std::stof(argv[++i]);
        } else if (a == "--screen-deg" && i + 1 < argc) {
            optWidthDeg = std::stof(argv[++i]);
        } else if (a == "--distance" && i + 1 < argc) {
            optDistance = std::stof(argv[++i]);
        } else if (a == "--steamvr") {
            steamvr = true;
        } else if (a == "--system-button-at" && i + 1 < argc) {
            pressAtSecond = std::stoi(argv[++i]);
        } else if (a == "--drop-every" && i + 1 < argc) {
            dropEvery = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (a == "--gpu-load" && i + 1 < argc) {
            vs.syntheticGpuWork = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (a == "--mode" && i + 1 < argc) mode = std::string(argv[++i]) == "wifi" ? host::LinkMode::Wifi : host::LinkMode::Usb;
        else if (a == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);
        else if (a == "--csv" && i + 1 < argc) csv = argv[++i];
        else if (a == "--no-adb") useAdb = false;
        else if (a == "--port-base" && i + 1 < argc) portBase = static_cast<uint16_t>(std::stoi(argv[++i]));  // con --no-adb: convivir con la app abierta
        else if (a == "--auto-pair") autoPair = true;
        else if (a == "--start-app") startApp = true;
        else if (a == "--at" && i + 2 < argc) {
            const int at = std::stoi(argv[++i]);
            const std::string kv = argv[++i];
            const auto eq = kv.find('=');
            if (eq == std::string::npos) return print("--at requiere segundos clave=valor"), 1;
            const std::string key = kv.substr(0, eq), value = kv.substr(eq + 1);
            timed.emplace_back(at, value == "true" || value == "false" ? proto::SetParam::ofBool(key, value == "true")
                                                                       : proto::SetParam::ofNumber(key, std::strtod(value.c_str(), nullptr)));
        } else if (a == "--set" && i + 1 < argc) {
            const std::string kv = argv[++i];
            const auto eq = kv.find('=');
            if (eq == std::string::npos) return print("--set requiere clave=valor"), 1;
            const std::string key = kv.substr(0, eq), value = kv.substr(eq + 1);
            char* end = nullptr;
            const double num = std::strtod(value.c_str(), &end);
            if (value == "true" || value == "false") params.push_back(proto::SetParam::ofBool(key, value == "true"));
            else if (!value.empty() && end && *end == '\0') params.push_back(proto::SetParam::ofNumber(key, num));
            else params.push_back(proto::SetParam::ofString(key, value));
        } else {
            print("uso: crvr_probe [--mode usb|wifi] [--seconds N] [--csv ruta] [--no-adb [--port-base N]] [--auto-pair] [--start-app] "
                  "[--set clave=valor]... [--at N clave=valor]... [--video 2560x1440@72] [--codec hevc|h264] [--bitrate 40000] [--preset 1-7] [--no-world-lock] "
                  "[--steamvr] [--desktop|--fixed|--ar [--no-head-mouse] [--curvature 0-1] [--screen-deg 20-150] "
                  "[--distance 0.6-4]]");
            return 1;
        }
    }
    ds.geometry = video::defaultGeometry(vs.desktopMode);
    if (optCurvature) ds.geometry.curvature = *optCurvature;
    if (optWidthDeg) ds.geometry.widthDeg = *optWidthDeg;
    if (optDistance) ds.geometry.distanceM = *optDistance;

    logInit(appDataDir() / L"logs" / L"probe.log");
    logSetSink([](const std::string& line) { print("  · " + line); });

    if (mode == host::LinkMode::Usb && useAdb && !setupAdbReverse(startApp)) return 3;

    const auto identity = host::loadOrCreateIdentity();
    host::HostConfig cfg;
    cfg.mode = mode;
    cfg.hostId = identity.hostId;
    cfg.hostName = identity.hostName;
    cfg.pairingFile = identity.pairingFile;
    if (portBase) {
        cfg.controlPort = portBase;
        cfg.trackingPort = static_cast<uint16_t>(portBase + 1);
        cfg.videoPort = static_cast<uint16_t>(portBase + 2);
        cfg.discoveryPort = 0;
    }
    host::HostServer server(cfg);
    video::VideoStreamer streamer;
    host::DriverBridge bridge;
    video::DesktopController desktop;
    server.setKeyframeCallback([&streamer] { streamer.requestKeyframe(); });
    if (desktopMode) {
        // SetCursorPos y la captura en píxeles físicos (la consola no declara DPI por monitor).
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        desktop.setSettings(ds);
        desktop.setHeadLocked(vs.desktopMode == video::DesktopMode::Fixed);  // fija delante: la cabeza no mueve el ratón
        vs.fromDesktop = true;
        streamer.setDesktop(&desktop);
        server.setTrackingCallback([&desktop](const proto::Tracking& t, uint64_t, std::optional<uint64_t>) {
            desktop.onPose(t.orientation.data(), (t.flags & proto::kTrackingRecentered) != 0);
        });
    } else if (steamvr) {
        std::string berr;
        if (!bridge.start(&berr)) return print("ERROR IPC: " + berr), 7;
        server.setTrackingCallback([&bridge](const proto::Tracking& t, uint64_t, std::optional<uint64_t> samplePc) {
            bridge.publishPose(t, samplePc.value_or(0));
        });
    }
    std::string err;
    if (!server.start(&err)) {
        print("ERROR: " + err);
        return 4;
    }
    if (!csv.empty() && !server.startRecording(csv, &err)) print("AVISO: " + err);
    if (video) {
        // Fase 4: si el teléfono informa del FOV de su visor (hasta 15 s de espera), el stream se adapta a él.
        for (int i = 0; i < 150 && !g_stop; ++i) {
            const auto snap = server.snapshot();
            if (snap.pairingPending && autoPair) server.respondPairing(true);
            if (auto t = host::viewerTangents(snap)) {
                vs.tanLeftEye = (*t)[0];
                vs.tanRightEye = (*t)[1];
                print(std::format("FOV del visor (con margen {:.0f} %): izq. {:.1f}° der. {:.1f}° arriba {:.1f}° abajo {:.1f}°",
                                  host::kDefaultOverscan * 100, std::atan(vs.tanLeftEye[0]) * 57.2958,
                                  std::atan(vs.tanLeftEye[1]) * 57.2958, std::atan(vs.tanLeftEye[2]) * 57.2958,
                                  std::atan(vs.tanLeftEye[3]) * 57.2958));
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (steamvr) {
            // Configuración del visor virtual para el driver: medio frame SBS por ojo, mismo FOV que el stream.
            ipc::Config ic;
            ic.eyeWidth = vs.encoder.width / 2;
            ic.eyeHeight = vs.encoder.height;
            ic.fps = vs.encoder.fps;
            for (int e = 0; e < 2; ++e)
                for (int k = 0; k < 4; ++k) ic.tan[e][k] = (e == 0 ? vs.tanLeftEye : vs.tanRightEye)[static_cast<size_t>(k)];
            if (auto g = video::createNvidiaDevice(nullptr))
                ic.adapterLuid = (static_cast<uint64_t>(static_cast<uint32_t>(g->luid.HighPart)) << 32) | g->luid.LowPart;
            bridge.setConfig(ic);
            bridge.setPhoneConnected(true);
            vs.fromSteamVR = true;
            streamer.setIpc(&bridge.mapping());
            print(std::format("Modo SteamVR: visor virtual {}x{} por ojo @ {} Hz. Inicia SteamVR ahora.", ic.eyeWidth, ic.eyeHeight, ic.fps));
        }
        proto::StreamConfig sc;
        sc.overscan = host::kDefaultOverscan;
        sc.configId = 1;
        sc.codec = vs.encoder.codec;
        sc.videoTransport = 1;  // TCP
        sc.streamWidth = static_cast<uint16_t>(vs.encoder.width);
        sc.streamHeight = static_cast<uint16_t>(vs.encoder.height);
        sc.fps = static_cast<uint16_t>(vs.encoder.fps);
        sc.bitrateKbps = vs.encoder.bitrateKbps;
        for (int e = 0; e < 2; ++e) {
            const auto& t = e == 0 ? vs.tanLeftEye : vs.tanRightEye;
            sc.eyeFov[e] = {std::atan(t[0]), std::atan(t[1]), std::atan(t[2]), std::atan(t[3])};
        }
        sc.ipdMeters = 0.063f;
        // Modos planos (layout 1 y 2): eyeFov[0] lleva la geometría de la pantalla (PROTOCOL.md, STREAM_CONFIG).
        if (vs.fromDesktop) video::applyDesktopLayout(sc, vs.desktopMode, ds.geometry);
        server.setStreamConfig(sc);
        streamer.setPoseProvider([&server]() -> std::optional<video::LatestPose> {
            video::LatestPose p;
            if (!server.latestPose(p.sample, p.samplePcNs)) return std::nullopt;
            return p;
        });
        streamer.setPcToPhone([&server](uint64_t pc) { return server.pcToPhone(pc); });
        streamer.setSink([&server, dropEvery, &simulatedDrops](const proto::VideoFrameHeader& h, std::span<const uint8_t> b) {
            // Pérdida simulada: el PC cree que lo envió; el teléfono debe detectar el hueco y pedir un IDR.
            if (dropEvery > 0 && (h.frameFlags & 1) == 0 && h.frameIndex % dropEvery == dropEvery / 2) {
                ++simulatedDrops;
                return true;
            }
            return server.sendVideoFrame(h, b);
        });
        if (!streamer.start(vs, &err)) {
            print("ERROR de vídeo: " + err);
            return 5;
        }
    }

    print(std::format("Escuchando {} s. Ctrl+C para terminar.", seconds));
    const auto t0 = std::chrono::steady_clock::now();
    uint64_t maxPackets = 0;
    uint32_t paramsSentForSession = 0;
    while (!g_stop && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(seconds)) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto s = server.snapshot();
        if (s.pairingPending && autoPair) server.respondPairing(true);
        if (s.state == host::SessionState::Connected && s.sessionId != paramsSentForSession && !params.empty()) {
            for (const auto& p : params) {
                server.sendParam(p);
                print(std::format("  → ajuste enviado: {} = {}", p.key, host::paramText(p)));
            }
            paramsSentForSession = s.sessionId;
        }
        maxPackets = s.stats.packets;
        for (auto it = timed.begin(); it != timed.end();) {
            if (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(it->first)) { ++it; continue; }
            server.sendParam(it->second);
            it = timed.erase(it);
        }
        if (steamvr && pressAtSecond > 0 &&
            std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(pressAtSecond) && !pressed) {
            pressed = true;
            bridge.pressSystemButton();
            print("  → botón de sistema pulsado");
        }
        if (steamvr) {
            const auto d = bridge.status();
            print(std::format("  driver: {} | pid {} | Present {} | poses a SteamVR {} | {}", d.driverLoaded ? "vivo" : "sin driver", d.driverPid,
                              d.presents, d.poseUpdates, d.text));
        }
        if (desktopMode) {
            const auto d = desktop.status();
            print(std::format("  escritorio: {}x{} | ratón por cabeza {} | cabeza yaw {:+.1f}° pitch {:+.1f}° | cursor ({}, {})",
                              d.output.width(), d.output.height(), d.headMouse ? "sí" : "no", d.head.yaw, d.head.pitch, d.cursorX,
                              d.cursorY));
        }
        if (video) {
            const auto v = streamer.stats();
            if (!v.error.empty() && !v.running) {
                print("ERROR de vídeo: " + v.error);
                g_stop = true;
            }
            print(std::format("  vídeo PC: {:.0f} fps {:.1f} Mbps | render {:.2f} cod {:.2f} p95 {:.2f} envío {:.2f} p95 {:.2f} ms | "
                              "{:.0f} KB/frame | enviados {} no enviados {} IDR {} | canal {} ack {}",
                              v.fps, v.mbps, v.renderMs.mean, v.encodeMs.mean, v.encodeMs.p95, v.sendMs.mean, v.sendMs.p95,
                              v.frameKB.mean, v.framesSent, v.framesNotSent, v.idrFrames, s.videoBound ? "sí" : "no",
                              s.streamAck ? std::to_string(s.streamAck->result) : std::string("-")));
            if (phoneParam(s, proto::param::kStatsVideoFps) >= 0)
                print(std::format("  vídeo teléfono: {:.0f} fps | inicio→recibido {:.1f} (p95 {:.1f}) | decod. {:.1f} (p95 {:.1f}) | "
                                  "inicio→pantalla {:.1f} (p95 {:.1f}) | pose→pantalla {:.1f} (p95 {:.1f}) ms | descartados {:.0f}",
                                  phoneParam(s, proto::param::kStatsVideoFps), phoneParam(s, proto::param::kStatsVideoRecvMs),
                                  phoneParam(s, proto::param::kStatsVideoRecvP95Ms), phoneParam(s, proto::param::kStatsVideoDecodeMs),
                                  phoneParam(s, proto::param::kStatsVideoDecodeP95Ms), phoneParam(s, proto::param::kStatsVideoDisplayMs),
                                  phoneParam(s, proto::param::kStatsVideoDisplayP95Ms), phoneParam(s, proto::param::kStatsVideoPoseMs),
                                  phoneParam(s, proto::param::kStatsVideoPoseP95Ms), phoneParam(s, proto::param::kStatsVideoDropped)));
            if (phoneParam(s, proto::param::kStatsDisplayFps) >= 0)
                print(std::format("  visor: pantalla {:.0f} Hz | tracking→presentación {:.1f} (p95 {:.1f}) | PC→presentación {:.1f} "
                                  "(p95 {:.1f}) | render p95 {:.2f} ms",
                                  phoneParam(s, proto::param::kStatsDisplayFps), phoneParam(s, proto::param::kStatsDisplayPoseMs),
                                  phoneParam(s, proto::param::kStatsDisplayPoseP95Ms), phoneParam(s, proto::param::kStatsDisplayPcMs),
                                  phoneParam(s, proto::param::kStatsDisplayPcP95Ms), phoneParam(s, proto::param::kStatsDisplayRenderMs)));
        }
        if (!s.hasTracking) {
            print(std::format("[{}] {}", host::stateName(s.state), s.helloValid ? s.hello.deviceModel : std::string("-")));
            continue;
        }
        const Quat q{s.lastTracking.orientation[0], s.lastTracking.orientation[1], s.lastTracking.orientation[2],
                     s.lastTracking.orientation[3]};
        const auto e = toEulerYXZ(q);
        const auto& L = s.stats.latencyMs;
        print(std::format("{:>6.1f} Hz | lat ms p50 {:.2f} p95 {:.2f} p99 {:.2f} max {:.2f} | llegada p95 {:.2f} ms hueco máx {:.1f} ms | "
                          "RTT {:.2f} ms | perdidos {} | yaw {:+7.1f} pitch {:+6.1f} roll {:+6.1f} | {}",
                          s.stats.rateHz, L.p50, L.p95, L.p99, L.max, s.stats.arrivalIntervalMs.p95, s.stats.maxArrivalGapMs,
                          nsToMs(s.clock.bestRttNs), s.stats.lost, e.yaw * kRadToDeg, e.pitch * kRadToDeg, e.roll * kRadToDeg,
                          s.trackingOverUdp ? "UDP" : "TCP"));
    }

    const auto s = server.snapshot();
    const auto v = streamer.stats();
    streamer.stop();
    server.stop();
    logSetSink(nullptr);
    print("");
    print("=== Resumen ===");
    print(std::format("Paquetes: {}  perdidos: {}  fuera de orden: {}", s.stats.packets, s.stats.lost, s.stats.outOfOrder));
    print(std::format("Intervalo entre muestras en el teléfono: media {:.3f} ms (≈ {:.0f} Hz), p95 {:.3f} ms, máx {:.3f} ms",
                      s.stats.sampleIntervalMs.mean, s.stats.sampleIntervalMs.mean > 0 ? 1000.0 / s.stats.sampleIntervalMs.mean : 0.0,
                      s.stats.sampleIntervalMs.p95, s.stats.sampleIntervalMs.max));
    print(std::format("Latencia IMU→PC (ms, últimas {} muestras): media {:.2f}  p50 {:.2f}  p95 {:.2f}  p99 {:.2f}  máx {:.2f}",
                      s.stats.latencyMs.count, s.stats.latencyMs.mean, s.stats.latencyMs.p50, s.stats.latencyMs.p95,
                      s.stats.latencyMs.p99, s.stats.latencyMs.max));
    print(std::format("Reloj: offset {:.3f} ms, mejor RTT {:.3f} ms ({} muestras)", nsToMs(s.clock.offsetNs), nsToMs(s.clock.bestRttNs),
                      s.clock.samples));
    if (s.hasPhoneStats)
        print(std::format("Teléfono: batería {}% {:.1f} °C, estado térmico {}, tracking {:.0f} Hz", s.phoneStats.batteryPercent,
                          s.phoneStats.batteryTempC, s.phoneStats.thermalStatus, s.phoneStats.trackingRateHz));
    for (const auto& p : s.phoneParams) print(std::format("  ajuste del teléfono {} = {}", p.key, host::paramText(p)));
    if (s.recording) print(std::format("CSV: {} ({} muestras)", s.recordingPath, s.recordedSamples));
    if (video) {
        print(std::format("Vídeo PC ({} {}x{} @ {} fps, {} kbps, P{}): GPU {} | NVENC API {}", video::codecName(vs.encoder.codec),
                          vs.encoder.width, vs.encoder.height, vs.encoder.fps, vs.encoder.bitrateKbps, vs.encoder.preset, v.gpuName,
                          v.nvencApi));
        print(std::format("  frames codificados {} enviados {} no enviados {} tarde {} IDR {} | {:.1f} MB enviados", v.framesEncoded,
                          v.framesSent, v.framesNotSent, v.framesLate, v.idrFrames, static_cast<double>(v.bytesSent) / 1e6));
        print(std::format("  render media {:.2f} p95 {:.2f} | codificación media {:.2f} p95 {:.2f} p99 {:.2f} máx {:.2f} | "
                          "envío media {:.2f} p95 {:.2f} máx {:.2f} | total PC p95 {:.2f} ms | frame medio {:.0f} KB (máx {:.0f})",
                          v.renderMs.mean, v.renderMs.p95, v.encodeMs.mean, v.encodeMs.p95, v.encodeMs.p99, v.encodeMs.max, v.sendMs.mean,
                          v.sendMs.p95, v.sendMs.max, v.totalPcMs.p95, v.frameKB.mean, v.frameKB.max));
        print(std::format("  canal: {} frames / {:.1f} MB, fallos {}, peticiones de IDR {}", s.videoFramesSent,
                          static_cast<double>(s.videoBytesSent) / 1e6, s.videoSendFailures, s.keyframeRequests));
        if (dropEvery > 0)
            print(std::format("  pérdidas simuladas: {} | recuperación medida en el teléfono (último segundo): {:.1f} ms",
                              simulatedDrops.load(), phoneParam(s, proto::param::kStatsVideoRecoveryMs)));
        if (s.streamAck) print(std::format("  STREAM_CONFIG_ACK: resultado {} {}", s.streamAck->result, s.streamAck->message));
        for (const auto& p : s.phoneParams)
            if (p.key == proto::param::kStatsVideoDecoder) print("  decodificador del teléfono: " + p.text);
        const double phoneFps = phoneParam(s, proto::param::kStatsVideoFps);
        if (phoneFps <= 0) {
            print("  El teléfono no informó frames mostrados.");
            return 6;
        }
    }
    return maxPackets > 0 ? 0 : 2;
}
