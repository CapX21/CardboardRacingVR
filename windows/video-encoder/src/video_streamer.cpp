#include "crvr/video/video_streamer.h"

#include <windows.h>
#include <dxgi.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <map>

#include "crvr/common/clock.h"
#include "crvr/common/log.h"
#include "crvr/video/desktop_view.h"
#include "crvr/video/gpu_device.h"
#include "crvr/video/test_pattern.h"

namespace crvr::video {

VideoStreamer::VideoStreamer() = default;
VideoStreamer::~VideoStreamer() { stop(); }

void VideoStreamer::setPoseProvider(PoseProvider p) { poseProvider_ = std::move(p); }
void VideoStreamer::setPcToPhone(PcToPhone f) { pcToPhone_ = std::move(f); }
void VideoStreamer::setSink(FrameSink s) { sink_ = std::move(s); }

bool VideoStreamer::start(const StreamSettings& s, std::string* err) {
    stop();
    if (s.encoder.width == 0 || s.encoder.height == 0 || s.encoder.fps == 0 || (s.encoder.width % 2) != 0) {
        if (err) *err = "resolución o fps no válidos";
        return false;
    }
    {
        std::lock_guard lock(mtx_);
        st_ = StreamerStats{};
        st_.settings = s;
        st_.running = true;
        renderMs_.clear();
        encodeMs_.clear();
        sendMs_.clear();
        frameKB_.clear();
        totalMs_.clear();
        fpsCounter_.reset();
        bytesWindow_ = 0;
        windowStartNs_ = 0;
    }
    if (s.fromDesktop && !desktop_) {
        if (err) *err = "modo escritorio sin controlador";
        return false;
    }
    stop_ = false;
    keyframeRequested_ = true;
    running_ = true;
    if (s.fromDesktop) desktop_->setActive(true);
    thread_ = std::thread([this, s] { run(s); });
    return true;
}

void VideoStreamer::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (desktop_) desktop_->setActive(false);
    running_ = false;
    std::lock_guard lock(mtx_);
    st_.running = false;
}

StreamerStats VideoStreamer::stats() const {
    std::lock_guard lock(mtx_);
    StreamerStats s = st_;
    s.renderMs = renderMs_.summary();
    s.encodeMs = encodeMs_.summary();
    s.sendMs = sendMs_.summary();
    s.frameKB = frameKB_.summary();
    s.totalPcMs = totalMs_.summary();
    return s;
}

void VideoStreamer::run(StreamSettings s) {
    SetThreadDescription(GetCurrentThread(), L"crvr-video");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    auto fail = [&](const std::string& e) {
        logError("Vídeo: {}", e);
        std::lock_guard lock(mtx_);
        st_.error = e;
        st_.running = false;
        running_ = false;
    };

    std::string err;
    auto gpu = createNvidiaDevice(&err);
    if (!gpu) return fail(err);
    const std::string api = NvencEncoder::driverApiVersion(nullptr);
    {
        std::lock_guard lock(mtx_);
        st_.gpuName = gpu->adapterName;
        st_.nvencApi = api;
    }
    TestPattern pattern;
    DesktopCapture capture;
    DesktopView desktopView;
    if (s.fromDesktop) {
        // Píxeles físicos para la duplicación y el cursor aunque el proceso no declare DPI por monitor.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!capture.init(gpu->device.Get(), &err)) return fail("escritorio: " + err);
        if (!desktopView.init(gpu->device.Get(), s.encoder.width, s.encoder.height, &err)) return fail(err);
        desktop_->setOutput(capture.rect(), capture.width(), capture.height());
    } else if (!s.fromSteamVR) {
        if (!pattern.init(gpu->device.Get(), s.encoder.width, s.encoder.height, &err)) return fail(err);
    }
    NvencEncoder enc;
    if (!enc.open(gpu->device.Get(), s.encoder, &err)) return fail(err);
    logInfo("Vídeo: {} {}x{} @ {} fps en {} (NVENC API del driver {})",
            s.fromDesktop ? "escritorio" : s.fromSteamVR ? "SteamVR" : "patrón", s.encoder.width, s.encoder.height, s.encoder.fps,
            gpu->adapterName, api);

    // Prioridad alta para el trabajo de GPU de este hilo (como hacen otros servidores de streaming VR).
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDev;
    if (SUCCEEDED(gpu->device.As(&dxgiDev))) dxgiDev->SetGPUThreadPriority(7);

    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    const uint64_t periodNs = 1'000'000'000ull / s.encoder.fps;
    uint64_t next = nowNs();
    uint32_t frameIndex = 0;
    EncodedFrame ef;

    // Modo SteamVR: texturas compartidas del driver (abiertas una vez por handle) y copia propia para NVENC.
    std::map<uint64_t, Microsoft::WRL::ComPtr<ID3D11Texture2D>> shared;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> ownTex;
    uint32_t lastWrite = 0;

    while (!stop_.load()) {
        ID3D11Texture2D* tex = nullptr;
        proto::VideoFrameHeader h;
        h.frameIndex = frameIndex;
        h.codec = s.encoder.codec;
        uint64_t tStart = 0;
        if (s.fromSteamVR) {
            if (!ipc_ || !ipc_->valid()) {
                Sleep(50);
                continue;
            }
            WaitForSingleObject(ipc_->frameEvent(), 100);
            const uint32_t w = (*ipc_)->frameWrite.load();
            if (w == 0 || w == lastWrite) continue;
            if (lastWrite != 0 && w - lastWrite > 1) {
                std::lock_guard lock(mtx_);
                st_.framesLate += w - lastWrite - 1;  // frames del driver que no dio tiempo a codificar
            }
            lastWrite = w;
            const ipc::FrameSlot slot = (*ipc_)->slots[(w - 1) % ipc::kFrameSlots];
            tStart = nowNs();
            if (slot.width != s.encoder.width || slot.height != s.encoder.height) {
                std::lock_guard lock(mtx_);
                st_.error = std::format("el driver entrega {}x{} y el stream es {}x{}", slot.width, slot.height, s.encoder.width,
                                        s.encoder.height);
                continue;
            }
            auto& st = shared[slot.sharedHandle];
            if (!st && FAILED(gpu->device->OpenSharedResource(reinterpret_cast<HANDLE>(slot.sharedHandle), IID_PPV_ARGS(&st)))) {
                shared.erase(slot.sharedHandle);
                continue;
            }
            Microsoft::WRL::ComPtr<IDXGIKeyedMutex> km;
            st.As(&km);
            if (!km || km->AcquireSync(1, 20) != S_OK) continue;
            if (!ownTex) {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = slot.width;
                td.Height = slot.height;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_RENDER_TARGET;
                gpu->device->CreateTexture2D(&td, nullptr, &ownTex);
            }
            gpu->context->CopyResource(ownTex.Get(), st.Get());
            km->ReleaseSync(0);
            tex = ownTex.Get();
            std::memcpy(h.renderOrientation.data(), slot.q, sizeof slot.q);
            h.poseSampleTimeNs = slot.poseSamplePhoneNs;
            // Frames de SteamVR: poseTargetTimeNs = instante del Present en el driver, en el reloj del teléfono.
            if (pcToPhone_) {
                if (auto ph = pcToPhone_(slot.presentPcNs)) h.poseTargetTimeNs = *ph;
            }
        }
        // Espera al siguiente tick (temporizador de alta resolución; si no existe, Sleep).
        const uint64_t now = nowNs();
        if (!s.fromSteamVR && next > now) {
            const int64_t waitNs = static_cast<int64_t>(next - now);
            if (timer) {
                LARGE_INTEGER due;
                due.QuadPart = -(waitNs / 100);
                SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0);
                WaitForSingleObject(timer, 100);
            } else {
                Sleep(static_cast<DWORD>(waitNs / 1'000'000));
            }
        }
        if (!s.fromSteamVR) tStart = nowNs();
        next += periodNs;
        if (!s.fromSteamVR && tStart > next + periodNs) {  // vamos más de un frame tarde: se recoloca la cadencia
            std::lock_guard lock(mtx_);
            st_.framesLate += (tStart - next) / periodNs;
            next = tStart + periodNs;
        }
        if (const uint32_t br = pendingBitrate_.exchange(0); br != 0) {
            if (!enc.setBitrate(br, &err)) logWarn("Vídeo: no se pudo cambiar el bitrate: {}", err);
            else {
                logInfo("Vídeo: bitrate {} kbps", br);
                std::lock_guard lock(mtx_);
                st_.settings.encoder.bitrateKbps = br;
            }
        }

        if (!s.fromSteamVR) {
            PatternParams pp;
            pp.frameIndex = frameIndex;
            pp.tanLeftEye = s.tanLeftEye;
            pp.tanRightEye = s.tanRightEye;
            pp.worldLocked = s.worldLocked;
            pp.syntheticWork = s.syntheticGpuWork;
            h.frameFlags = 1u << 2;  // patrón de prueba
            if (poseProvider_) {
                if (auto pose = poseProvider_()) {
                    pp.orientation = pose->sample.orientation;
                    h.renderOrientation = pose->sample.orientation;
                    h.poseSampleTimeNs = pose->sample.sampleTimeNs;
                }
            }
            // En el patrón de prueba, poseTargetTimeNs = instante de inicio del frame en el PC, en el reloj del teléfono:
            // permite al teléfono medir PC→recepción→decodificación→pantalla sin estimaciones (PROTOCOL.md §8).
            if (pcToPhone_) {
                if (auto ph = pcToPhone_(tStart)) h.poseTargetTimeNs = *ph;
            }
            if (s.fromDesktop) {
                // Mismos tiempos que el patrón (render en el PC al empezar el frame), bit3 = escritorio y bit4 =
                // escritorio plano (lo dibuja el teléfono).
                const bool flat = desktopFlat(s.desktopMode);
                h.frameFlags = (1u << 2) | (1u << 3) | (flat ? (1u << 4) : 0u);
                std::string cerr;
                capture.update(gpu->context.Get(), &cerr);
                if (!cerr.empty()) logWarn("Escritorio: {}", cerr);
                const DesktopSettings ds = desktop_->settings();
                const DesktopViewState v = desktop_->view(pp.orientation.data());
                DesktopViewParams dp;
                dp.render = v.render;
                dp.tanLeftEye = s.tanLeftEye;
                dp.tanRightEye = s.tanRightEye;
                dp.geometry = ds.geometry;
                dp.geometry.aspect = static_cast<float>(capture.height()) / static_cast<float>(std::max(capture.width(), 1u));
                dp.ipdM = ds.ipdM;
                dp.cursorU = v.cursorU;
                dp.cursorV = v.cursorV;
                dp.desktopWidth = capture.width();
                dp.desktopHeight = capture.height();
                dp.flat = flat;
                tex = desktopView.render(gpu->context.Get(), capture.hasFrame() ? capture.srv() : nullptr, dp);
            } else {
                tex = pattern.render(gpu->context.Get(), pp);
            }
        }
        // No se espera a la GPU aquí: NVENC sincroniza solo al mapear la textura. Esperar con una consulta para separar
        // tiempos dejaba la GPU ociosa entre pasos y bajaba la cadencia (medido: 72 → 62–66 fps a 1440p). Por eso
        // "codificación" incluye el render del patrón en la GPU; "render" es solo el envío de comandos en la CPU.
        const uint64_t tRendered = nowNs();
        const bool idr = keyframeRequested_.exchange(false);
        if (!enc.encode(tex, idr, ef, &err)) {
            enc.close();
            return fail(err);
        }
        const uint64_t tEncoded = nowNs();
        if (ef.idr) h.frameFlags |= 1u << 0;
        if (ef.hasParameterSets) h.frameFlags |= 1u << 1;
        h.bitstreamSize = static_cast<uint32_t>(ef.data.size());
        h.pcLatencyUs = static_cast<uint32_t>((tEncoded - tStart) / 1000);
        const bool sent = sink_ ? sink_(h, ef.data) : false;
        const uint64_t tSent = nowNs();
        if (!sent) keyframeRequested_ = true;  // el próximo frame que llegue al teléfono debe poder decodificarse solo

        {
            std::lock_guard lock(mtx_);
            ++st_.framesEncoded;
            if (ef.idr) ++st_.idrFrames;
            if (sent) {
                ++st_.framesSent;
                st_.bytesSent += ef.data.size();
                bytesWindow_ += ef.data.size();
            } else {
                ++st_.framesNotSent;
            }
            renderMs_.add(static_cast<float>(tRendered - tStart) / 1e6f);
            encodeMs_.add(static_cast<float>(tEncoded - tRendered) / 1e6f);
            sendMs_.add(static_cast<float>(tSent - tEncoded) / 1e6f);
            totalMs_.add(static_cast<float>(tSent - tStart) / 1e6f);
            frameKB_.add(static_cast<float>(ef.data.size()) / 1024.0f);
            if (windowStartNs_ == 0) windowStartNs_ = tSent;
            if (fpsCounter_.add(tSent)) st_.fps = fpsCounter_.rate();
            if (tSent - windowStartNs_ >= 1'000'000'000ull) {
                st_.mbps = static_cast<float>(static_cast<double>(bytesWindow_) * 8.0 / 1e6 /
                                              (static_cast<double>(tSent - windowStartNs_) / 1e9));
                bytesWindow_ = 0;
                windowStartNs_ = tSent;
            }
        }
        ++frameIndex;
    }
    if (timer) CloseHandle(timer);
    enc.close();
    std::lock_guard lock(mtx_);
    st_.running = false;
    running_ = false;
    logInfo("Vídeo detenido");
}

}  // namespace crvr::video
