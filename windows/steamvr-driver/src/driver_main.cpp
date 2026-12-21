// driver_cardboardracing.dll — visor virtual de SteamVR para Cardboard Racing VR (Fase 5).
//
// Dentro de vrserver.exe. El trabajo de red, vídeo y teléfono lo hace el host (CardboardRacingVR.exe) en otro
// proceso; aquí solo:
//   · se declara el HMD (propiedades, FOV, resolución, frecuencia) con los datos que publica el host por IPC;
//   · se entregan las poses del teléfono a SteamVR (velocidad angular 0: la predicción la hacen host y teléfono);
//   · en DirectMode se reciben las capas de cada ojo, se componen en una textura SBS compartida y se avisa al host.
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "crvr/common/clock.h"
#include "crvr/common/ipc.h"
#include "crvr/common/paths.h"
#include "d3d_compositor.h"
#include "openvr_driver.h"

using namespace vr;

namespace crvr::driver {
namespace {

void log(const std::string& s) {
    if (VRDriverLog()) VRDriverLog()->Log(("[CardboardRacingVR] " + s + "\n").c_str());
}

bool hostProcessRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, L"CardboardRacingVR.exe") == 0;
    CloseHandle(snap);
    return found;
}

// SteamVR arrancó antes que la app (lo hace solo cuando una web pide WebXR o un juego OpenXR lo abre): se abre la app
// con la ruta que ella misma deja en %LOCALAPPDATA%\CardboardRacingVR\host-path.txt.
bool launchHost(std::string* why) {
    if (hostProcessRunning()) {
        *why = "la app ya está abierta pero sin servidor (activa \"Iniciar al abrir\" o pulsa Iniciar)";
        return false;
    }
    std::ifstream f(appDataDir() / L"host-path.txt", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string u8 = ss.str();
    if (u8.empty()) {
        *why = "no se sabe dónde está la app (ábrela una vez a mano)";
        return false;
    }
    const std::filesystem::path exe(std::u8string(u8.begin(), u8.end()));
    std::error_code ec;
    if (!std::filesystem::exists(exe, ec)) {
        *why = "la app ya no está en " + u8;
        return false;
    }
    const auto dir = exe.parent_path();
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), L"--steamvr", dir.c_str(), SW_SHOWMINNOACTIVE)) <= 32) {
        *why = "no se pudo abrir " + u8;
        return false;
    }
    log("SteamVR arrancó antes que la app: abriendo " + u8);
    return true;
}

HmdQuaternion_t toHmdQuat(const float q[4]) { return HmdQuaternion_t{q[3], q[0], q[1], q[2]}; }

// Universo de tracking propio ("CRVR" en ASCII). 0 es inválido y 1 está reservado (Oculus).
constexpr uint64_t kUniverseId = 0x43525652;
constexpr float kSeatedEyeHeightM = 1.2f;

std::string chaperoneJson() {
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  R"({"jsonid":"chaperone_info","version":5,"time":"2026-11-30T00:00:00",)"
                  R"("universes":[{"universeID":"%llu","play_area":[1.5,1.5],"collision_bounds":[],)"
                  R"("seated":{"translation":[0,0,0],"yaw":0},"standing":{"translation":[0,%.2f,0],"yaw":0}}]})",
                  static_cast<unsigned long long>(kUniverseId), kSeatedEyeHeightM);
    return buf;
}

// Rotación de una matriz 3×4 de SteamVR → cuaternión (x, y, z, w).
void matToQuat(const HmdMatrix34_t& m, float out[4]) {
    const float t = m.m[0][0] + m.m[1][1] + m.m[2][2];
    float w, x, y, z;
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2;
        w = 0.25f * s;
        x = (m.m[2][1] - m.m[1][2]) / s;
        y = (m.m[0][2] - m.m[2][0]) / s;
        z = (m.m[1][0] - m.m[0][1]) / s;
    } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2;
        w = (m.m[2][1] - m.m[1][2]) / s;
        x = 0.25f * s;
        y = (m.m[0][1] + m.m[1][0]) / s;
        z = (m.m[0][2] + m.m[2][0]) / s;
    } else if (m.m[1][1] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2;
        w = (m.m[0][2] - m.m[2][0]) / s;
        x = (m.m[0][1] + m.m[1][0]) / s;
        y = 0.25f * s;
        z = (m.m[1][2] + m.m[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2;
        w = (m.m[1][0] - m.m[0][1]) / s;
        x = (m.m[0][2] + m.m[2][0]) / s;
        y = (m.m[1][2] + m.m[2][1]) / s;
        z = 0.25f * s;
    }
    out[0] = x; out[1] = y; out[2] = z; out[3] = w;
}

// Historial de poses entregadas a SteamVR, para saber de qué muestra del teléfono salió cada frame.
class PoseHistory {
public:
    void push(const ipc::Pose& p) {
        std::lock_guard lock(m_);
        buf_[next_++ % buf_.size()] = p;
    }
    // La pose más parecida (mayor |q·q'|) a la orientación dada.
    bool match(const float q[4], ipc::Pose& out) {
        std::lock_guard lock(m_);
        // Con la cabeza quieta muchas poses son casi idénticas: entre las equivalentes se elige la más reciente.
        float best = -1;
        for (const auto& p : buf_) {
            if (!p.valid) continue;
            const float d = std::fabs(p.q[0] * q[0] + p.q[1] * q[1] + p.q[2] * q[2] + p.q[3] * q[3]);
            if (d > best + 1e-7f || (d >= best - 1e-7f && p.samplePhoneNs > out.samplePhoneNs)) {
                best = std::max(best, d);
                out = p;
            }
        }
        return best > 0.9999f;
    }

private:
    std::mutex m_;
    std::array<ipc::Pose, 360> buf_{};
    size_t next_ = 0;
};

// -------------------------------------------------------------------------------------------------
// Posición de la cabeza por cámara (app de seguimiento, mensajes "head"). La orientación sigue viniendo solo del
// teléfono; la cámara aporta el desplazamiento: inclinarte, asomarte, acercarte a los retrovisores.
//   · Referencia (posición cero): primera muestra, cada recentrado (teléfono, volante o PC) y "Poner a cero" en la app.
//   · La cámara da 20–30 fps: se interpola entre las dos últimas muestras (va una muestra por detrás) para que el
//     movimiento sea continuo a la frecuencia de poses del teléfono.
//   · Sin datos durante 1 s (cara tapada, app cerrada): vuelve despacio al origen; al recuperarla, transición suave.
class HeadPosition {
public:
    struct Vec {
        double x = 0, y = 0, z = 0;
    };

    // Hilo UDP. p: cabeza respecto a la cámara, en metros (x a tu derecha, y arriba, z distancia a la cámara).
    void push(bool present, const Vec& p, uint32_t zero, uint64_t ns) {
        std::lock_guard lock(m_);
        if (zero != zeroSeen_) {
            zeroSeen_ = zero;
            zeroPending_ = true;
        }
        if (!present) return;
        const bool stale = curNs_ == 0 || ns - curNs_ > kLostNs;
        if (zeroPending_ || !haveRef_) {
            ref_ = p;
            haveRef_ = true;
            zeroPending_ = false;
            prev_ = cur_ = Vec{};
            if (stale) acquiredNs_ = ns;
            curNs_ = ns;
            outliers_ = 0;
            return;
        }
        // Mundo sentado de SteamVR: x derecha, y arriba, z hacia atrás (alejarte de la cámara = ir hacia atrás).
        const Vec d{std::clamp(p.x - ref_.x, -0.5, 0.5), std::clamp(p.y - ref_.y, -0.5, 0.5), std::clamp(p.z - ref_.z, -0.6, 0.6)};
        // Un salto de más de 20 cm entre fotogramas es imposible sentado: falsa detección. Si se repite, se acepta.
        if (!stale && std::hypot(d.x - cur_.x, d.y - cur_.y, d.z - cur_.z) > 0.20 && ++outliers_ < 4) return;
        outliers_ = 0;
        if (stale) {
            acquiredNs_ = ns;
            prev_ = d;   // tras una pérdida no se interpola desde el valor antiguo
        } else {
            interval_ += 0.2 * (std::clamp((ns - curNs_) * 1e-9, 0.01, 0.1) - interval_);
            prev_ = cur_;
        }
        cur_ = d;
        curNs_ = ns;
    }
    // Recentrado: la siguiente muestra pasa a ser la posición cero.
    void rezero() {
        std::lock_guard lock(m_);
        zeroPending_ = true;
    }
    // Hilo de poses del HMD: desplazamiento a aplicar ahora.
    Vec get(uint64_t now) {
        std::lock_guard lock(m_);
        Vec target;
        double tau = 0.6;
        if (curNs_ != 0 && now >= curNs_ && now - curNs_ < kLostNs) {
            const double a = std::clamp((now - curNs_) * 1e-9 / interval_, 0.0, 1.0);
            target = {prev_.x + (cur_.x - prev_.x) * a, prev_.y + (cur_.y - prev_.y) * a, prev_.z + (cur_.z - prev_.z) * a};
            tau = now - acquiredNs_ < 1'000'000'000ull ? 0.25 : 0.02;
        } else if (curNs_ != 0 && now < curNs_) {
            target = out_;
        }
        const double dt = outNs_ != 0 && now > outNs_ ? std::min((now - outNs_) * 1e-9, 0.1) : 0.0;
        outNs_ = now;
        const double k = 1.0 - std::exp(-dt / tau);
        out_ = {out_.x + (target.x - out_.x) * k, out_.y + (target.y - out_.y) * k, out_.z + (target.z - out_.z) * k};
        return out_;
    }
    // Último valor entregado (para el mando de mano, sin tocar el suavizado).
    Vec peek() {
        std::lock_guard lock(m_);
        return out_;
    }

private:
    static constexpr uint64_t kLostNs = 1'000'000'000ull;
    std::mutex m_;
    Vec ref_, prev_, cur_, out_;
    bool haveRef_ = false, zeroPending_ = false;
    uint32_t zeroSeen_ = 0;
    int outliers_ = 0;
    uint64_t curNs_ = 0, acquiredNs_ = 0, outNs_ = 0;
    double interval_ = 0.04;   // intervalo medio entre muestras de la cámara (s)
};

// -------------------------------------------------------------------------------------------------
class Hmd final : public ITrackedDeviceServerDriver, public IVRDisplayComponent, public IVRDriverDirectModeComponent {
public:
    Hmd(ipc::Mapping& shm, HeadPosition* head) : shm_(shm), head_(head) {
        ipc::Config c;
        if (shm_.valid() && ipc::seqRead(shm_->configSeq, shm_->config, c)) cfg_ = c;
    }

    EVRInitError Activate(uint32_t objectId) override {
        id_ = objectId;
        const PropertyContainerHandle_t p = VRProperties()->TrackedDeviceToPropertyContainer(id_);
        VRProperties()->SetStringProperty(p, Prop_ModelNumber_String, "Cardboard Racing VR");
        VRProperties()->SetStringProperty(p, Prop_ManufacturerName_String, "Cardboard Racing VR");
        VRProperties()->SetStringProperty(p, Prop_TrackingSystemName_String, "cardboardracing");
        VRProperties()->SetStringProperty(p, Prop_RenderModelName_String, "generic_hmd");
        VRProperties()->SetFloatProperty(p, Prop_UserIpdMeters_Float, cfg_.ipdMeters);
        VRProperties()->SetFloatProperty(p, Prop_UserHeadToEyeDepthMeters_Float, 0.0f);
        VRProperties()->SetFloatProperty(p, Prop_DisplayFrequency_Float, static_cast<float>(cfg_.fps));
        VRProperties()->SetFloatProperty(p, Prop_SecondsFromVsyncToPhotons_Float, cfg_.secondsFromVsyncToPhotons);
        VRProperties()->SetBoolProperty(p, Prop_IsOnDesktop_Bool, false);
        VRProperties()->SetBoolProperty(p, Prop_DisplayDebugMode_Bool, false);
        VRProperties()->SetBoolProperty(p, Prop_HasDisplayComponent_Bool, true);
        VRProperties()->SetBoolProperty(p, Prop_HasDriverDirectModeComponent_Bool, true);
        VRProperties()->SetBoolProperty(p, Prop_DriverDirectModeSendsVsyncEvents_Bool, true);
        VRProperties()->SetBoolProperty(p, Prop_WillDriftInYaw_Bool, true);
        VRProperties()->SetBoolProperty(p, Prop_DeviceProvidesBatteryStatus_Bool, false);
        VRProperties()->SetInt32Property(p, Prop_DeviceClass_Int32, TrackedDeviceClass_HMD);
        if (cfg_.adapterLuid) VRProperties()->SetUint64Property(p, Prop_GraphicsAdapterLuid_Uint64, cfg_.adapterLuid);
        // Chaperone propio (documentación de drivers de OpenVR, "Chaperone"; ojo: SteamVR exige la clave "jsonid", no
        // "json_id" como dice esa documentación): sin un universo válido SteamVR da la pose
        // del universo SENTADO como inválida (estado del chaperone 200) y los juegos sentados —Assetto Corsa— quedan
        // tapados por el fundido gris de "tracking perdido". Espacio bruto: la cabeza en reposo en el origen.
        //   sentado: origen = cabeza (traslación 0);  de pie: suelo 1,2 m por debajo (altura de los ojos sentado).
        // translation es el desplazamiento de bruto → universo (pos_universo = R(yaw)·pos_bruto + t).
        // Es una cadena en memoria: SteamVR no escribe en ella al recentrar (no se toca chaperone_info.vrchap).
        VRProperties()->SetUint64Property(p, Prop_CurrentUniverseId_Uint64, kUniverseId);
        VRProperties()->SetBoolProperty(p, Prop_DriverProvidedChaperoneVisibility_Bool, false);
        VRProperties()->SetStringProperty(p, Prop_DriverProvidedChaperoneJson_String, chaperoneJson().c_str());
        // Sensor de proximidad virtual: "puesto" mientras el teléfono está conectado al host. SteamVR no duerme un HMD
        // con /proximity = true aunque la orientación no cambie (wiki de OpenVR, "Device sleep states"); sin él entra
        // en standby a los 5 s de quietud (power.turnOffScreensTimeout), p. ej. mientras carga un juego.
        if (VRDriverInput()->CreateBooleanComponent(p, "/proximity", &proximity_) != VRInputError_None) {
            proximity_ = k_ulInvalidInputComponentHandle;
            log("No se pudo crear /proximity");
        }

        std::string err;
        if (!compositor_.init(cfg_.adapterLuid, &err)) log("D3D11: " + err);
        else log("Compositor en " + compositor_.adapterName());
        log("HMD activado: " + std::to_string(cfg_.eyeWidth) + "x" + std::to_string(cfg_.eyeHeight) + " por ojo @ " +
            std::to_string(cfg_.fps) + " Hz");

        running_ = true;
        poseThread_ = std::thread([this] { poseLoop(); });
        vsyncThread_ = std::thread([this] { vsyncLoop(); });
        return VRInitError_None;
    }

    void Deactivate() override {
        running_ = false;
        if (poseThread_.joinable()) poseThread_.join();
        if (vsyncThread_.joinable()) vsyncThread_.join();
        compositor_.shutdown();
        id_ = k_unTrackedDeviceIndexInvalid;
    }

    void EnterStandby() override {}

    void* GetComponent(const char* name) override {
        if (std::strcmp(name, IVRDisplayComponent_Version) == 0) return static_cast<IVRDisplayComponent*>(this);
        if (std::strcmp(name, IVRDriverDirectModeComponent_Version) == 0) return static_cast<IVRDriverDirectModeComponent*>(this);
        return nullptr;
    }

    void DebugRequest(const char*, char* resp, uint32_t size) override {
        if (size) resp[0] = 0;
    }

    DriverPose_t GetPose() override {
        std::lock_guard lock(poseMtx_);
        return pose_;
    }

    // --- IVRDisplayComponent ---
    void GetWindowBounds(int32_t* x, int32_t* y, uint32_t* w, uint32_t* h) override {
        *x = 0; *y = 0; *w = cfg_.eyeWidth * 2; *h = cfg_.eyeHeight;
    }
    bool IsDisplayOnDesktop() override { return false; }
    bool IsDisplayRealDisplay() override { return false; }
    void GetRecommendedRenderTargetSize(uint32_t* w, uint32_t* h) override { *w = cfg_.eyeWidth; *h = cfg_.eyeHeight; }
    void GetEyeOutputViewport(EVREye eye, uint32_t* x, uint32_t* y, uint32_t* w, uint32_t* h) override {
        *x = eye == Eye_Left ? 0 : cfg_.eyeWidth; *y = 0; *w = cfg_.eyeWidth; *h = cfg_.eyeHeight;
    }
    void GetProjectionRaw(EVREye eye, float* left, float* right, float* top, float* bottom) override {
        const float* t = cfg_.tan[eye == Eye_Left ? 0 : 1];
        // OpenVR: izquierda y arriba negativas (arriba = −Y de la imagen).
        *left = -t[0]; *right = t[1]; *top = -t[2]; *bottom = t[3];
    }
    DistortionCoordinates_t ComputeDistortion(EVREye, float u, float v) override {
        // Sin distorsión: la corrección de lentes la hace el teléfono.
        DistortionCoordinates_t c;
        c.rfRed[0] = c.rfGreen[0] = c.rfBlue[0] = u;
        c.rfRed[1] = c.rfGreen[1] = c.rfBlue[1] = v;
        return c;
    }
    bool ComputeInverseDistortion(HmdVector2_t* r, EVREye, uint32_t, float u, float v) override {
        r->v[0] = u; r->v[1] = v;
        return true;
    }

    // --- IVRDriverDirectModeComponent ---
    void CreateSwapTextureSet(uint32_t pid, const SwapTextureSetDesc_t* d, SwapTextureSet_t* out) override {
        uint64_t h[3]{};
        std::string err;
        if (!compositor_.createSwapSet(pid, d->nWidth, d->nHeight, d->nFormat, h, &err)) log("CreateSwapTextureSet: " + err);
        log("CreateSwapTextureSet pid " + std::to_string(pid) + ": " + std::to_string(d->nWidth) + "x" + std::to_string(d->nHeight) +
            " formato DXGI " + std::to_string(d->nFormat) + " muestras " + std::to_string(d->nSampleCount));
        for (int i = 0; i < 3; ++i) out->rSharedTextureHandles[i] = h[i];
        out->unTextureFlags = 0;
    }
    void DestroySwapTextureSet(SharedTextureHandle_t h) override { compositor_.destroySwapSet(h); }
    void DestroyAllSwapTextureSets(uint32_t pid) override { compositor_.destroyAllSwapSets(pid); }
    void GetNextSwapTextureSetIndex(SharedTextureHandle_t[2], uint32_t (*idx)[2]) override {
        (*idx)[0] = ((*idx)[0] + 1) % 3;
        (*idx)[1] = ((*idx)[1] + 1) % 3;
    }
    void SubmitLayer(const SubmitLayerPerEye_t (&perEye)[2]) override {
        std::array<Layer, 2> l;
        for (int e = 0; e < 2; ++e) {
            l[e].texture = perEye[e].hTexture;
            l[e].uMin = perEye[e].bounds.uMin;
            l[e].vMin = perEye[e].bounds.vMin;
            l[e].uMax = perEye[e].bounds.uMax;
            l[e].vMax = perEye[e].bounds.vMax;
        }
        if (layers_.empty()) matToQuat(perEye[0].mHmdPose, frameQ_);
        layers_.push_back(l);
    }
    void Present(SharedTextureHandle_t syncTexture) override {
        const uint64_t presentNs = nowNs();
        const int slot = compositor_.compose(layers_, syncTexture, cfg_.eyeWidth, cfg_.eyeHeight, shm_.valid() ? shm_.get() : nullptr);
        if (++diagPresents_ <= 5 || diagPresents_ % 600 == 0) {
            log("Present " + std::to_string(diagPresents_) + ": " + std::to_string(layers_.size()) + " capas, ranura " +
                std::to_string(slot) + ", texturas conocidas " + std::to_string(compositor_.knownLayerTextures(layers_)) +
                ", sync " + (syncTexture ? "sí" : "no"));
        }
        if (slot >= 0 && shm_.valid()) {
            auto& s = shm_->slots[slot];
            ipc::Pose src;
            const bool matched = history_.match(frameQ_, src);
            std::memcpy(s.q, frameQ_, sizeof s.q);
            s.poseSamplePhoneNs = matched ? src.samplePhoneNs : 0;
            s.presentPcNs = presentNs;
            s.frameIndex = frameCounter_++;
            shm_->frameWrite.fetch_add(1);
            shm_->driverPresents.fetch_add(1);
            SetEvent(shm_.frameEvent());
        }
        layers_.clear();
    }
    void PostPresent(const Throttling_t*) override {}

    // IPD en caliente: el asistente de calibración de la app la cambia con SteamVR en marcha.
    void updateIpd(float ipd) {
        if (id_ == k_unTrackedDeviceIndexInvalid || ipd < 0.045f || ipd > 0.085f || std::fabs(ipd - cfg_.ipdMeters) < 1e-4f) return;
        cfg_.ipdMeters = ipd;
        VRProperties()->SetFloatProperty(VRProperties()->TrackedDeviceToPropertyContainer(id_), Prop_UserIpdMeters_Float, ipd);
        HmdMatrix34_t l = {{{1, 0, 0, -ipd * 0.5f}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
        HmdMatrix34_t r = {{{1, 0, 0, ipd * 0.5f}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
        VRServerDriverHost()->SetDisplayEyeToHead(id_, l, r);
        log("IPD cambiada a " + std::to_string(ipd * 1000.0f) + " mm");
    }

    // Lo llama el proveedor en cada RunFrame.
    void updateProximity(bool worn) {
        if (proximity_ == k_ulInvalidInputComponentHandle || (proximityKnown_ && worn == proximityWorn_)) return;
        VRDriverInput()->UpdateBooleanComponent(proximity_, worn, 0);
        proximityKnown_ = true;
        proximityWorn_ = worn;
        log(std::string("Proximidad: ") + (worn ? "teléfono conectado (sin standby)" : "teléfono desconectado"));
    }

private:
    void poseLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        while (running_) {
            if (!shm_.valid()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            WaitForSingleObject(shm_.poseEvent(), 20);
            ipc::Pose p;
            if (!ipc::seqRead(shm_->poseSeq, shm_->pose, p) || !p.valid) continue;
            history_.push(p);
            DriverPose_t dp{};
            dp.poseIsValid = true;
            dp.deviceIsConnected = true;
            dp.result = TrackingResult_Running_OK;
            dp.qWorldFromDriverRotation = HmdQuaternion_t{1, 0, 0, 0};
            dp.qDriverFromHeadRotation = HmdQuaternion_t{1, 0, 0, 0};
            dp.qRotation = toHmdQuat(p.q);
            dp.poseTimeOffset = 0;  // sin extrapolación de SteamVR (velocidad 0)
            if (head_) {
                const HeadPosition::Vec h = head_->get(nowNs());
                dp.vecPosition[0] = h.x;
                dp.vecPosition[1] = h.y;
                dp.vecPosition[2] = h.z;
            }
            {
                std::lock_guard lock(poseMtx_);
                pose_ = dp;
            }
            if (id_ != k_unTrackedDeviceIndexInvalid) VRServerDriverHost()->TrackedDevicePoseUpdated(id_, dp, sizeof dp);
            shm_->driverPoseUpdates.fetch_add(1);
        }
    }

    void vsyncLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        const uint64_t period = 1'000'000'000ull / (cfg_.fps ? cfg_.fps : 72);
        uint64_t next = nowNs() + period;
        while (running_) {
            const uint64_t now = nowNs();
            if (next > now && timer) {
                LARGE_INTEGER due;
                due.QuadPart = -static_cast<LONGLONG>((next - now) / 100);
                SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0);
                WaitForSingleObject(timer, 100);
            }
            next += period;
            if (nowNs() > next + period) next = nowNs() + period;
            VRServerDriverHost()->VsyncEvent(0);
        }
        if (timer) CloseHandle(timer);
    }

    ipc::Mapping& shm_;
    HeadPosition* head_ = nullptr;
    ipc::Config cfg_;
    uint32_t id_ = k_unTrackedDeviceIndexInvalid;
    D3DCompositor compositor_;
    std::vector<std::array<Layer, 2>> layers_;
    float frameQ_[4] = {0, 0, 0, 1};
    uint32_t frameCounter_ = 0;
    uint64_t diagPresents_ = 0;
    VRInputComponentHandle_t proximity_ = k_ulInvalidInputComponentHandle;
    bool proximityKnown_ = false, proximityWorn_ = false;
    PoseHistory history_;
    std::mutex poseMtx_;
    DriverPose_t pose_{};
    std::atomic<bool> running_{false};
    std::thread poseThread_, vsyncThread_;
};

// -------------------------------------------------------------------------------------------------
// Mando virtual sin posición con un único botón de sistema. Sin mandos físicos no habría forma de cerrar el dashboard
// que SteamVR abre al arrancar (y que oscurece la escena). Lo pulsa el host o, una vez, el propio driver al arrancar.
class Remote final : public ITrackedDeviceServerDriver {
public:
    EVRInitError Activate(uint32_t objectId) override {
        id_ = objectId;
        const PropertyContainerHandle_t p = VRProperties()->TrackedDeviceToPropertyContainer(id_);
        VRProperties()->SetStringProperty(p, Prop_ModelNumber_String, "Cardboard Racing VR Remote");
        VRProperties()->SetStringProperty(p, Prop_ManufacturerName_String, "Cardboard Racing VR");
        VRProperties()->SetStringProperty(p, Prop_TrackingSystemName_String, "cardboardracing");
        VRProperties()->SetStringProperty(p, Prop_ControllerType_String, "crvr_remote");
        VRProperties()->SetStringProperty(p, Prop_InputProfilePath_String, "{cardboardracing}/input/crvr_remote_profile.json");
        // SteamVR solo atiende el botón de sistema de los mandos de mano (/user/hand/*).
        VRProperties()->SetInt32Property(p, Prop_ControllerRoleHint_Int32, TrackedControllerRole_LeftHand);
        VRProperties()->SetInt32Property(p, Prop_DeviceClass_Int32, TrackedDeviceClass_Controller);
        VRProperties()->SetBoolProperty(p, Prop_NeverTracked_Bool, true);
        VRProperties()->SetBoolProperty(p, Prop_DeviceProvidesBatteryStatus_Bool, false);
        VRDriverInput()->CreateBooleanComponent(p, "/input/system/click", &system_);
        DriverPose_t dp{};
        dp.poseIsValid = false;
        dp.deviceIsConnected = true;
        dp.result = TrackingResult_Running_OutOfRange;
        dp.qWorldFromDriverRotation = dp.qDriverFromHeadRotation = dp.qRotation = HmdQuaternion_t{1, 0, 0, 0};
        VRServerDriverHost()->TrackedDevicePoseUpdated(id_, dp, sizeof dp);
        log("Mando virtual (botón de sistema) activado");
        return VRInitError_None;
    }
    void Deactivate() override { id_ = k_unTrackedDeviceIndexInvalid; }
    void EnterStandby() override {}
    void* GetComponent(const char*) override { return nullptr; }
    void DebugRequest(const char*, char* r, uint32_t n) override { if (n) r[0] = 0; }
    DriverPose_t GetPose() override {
        DriverPose_t dp{};
        dp.deviceIsConnected = true;
        dp.result = TrackingResult_Running_OutOfRange;
        dp.qWorldFromDriverRotation = dp.qDriverFromHeadRotation = dp.qRotation = HmdQuaternion_t{1, 0, 0, 0};
        return dp;
    }

    // Llamado en cada RunFrame: genera pulsaciones de ~150 ms.
    void update(uint64_t now) {
        if (id_ == k_unTrackedDeviceIndexInvalid || system_ == k_ulInvalidInputComponentHandle) return;
        if (pressing_ && now >= releaseAt_) {
            VRDriverInput()->UpdateBooleanComponent(system_, false, 0);
            pressing_ = false;
            nextAllowed_ = now + 300'000'000ull;
        } else if (!pressing_ && pending_ > 0 && now >= nextAllowed_) {
            VRDriverInput()->UpdateBooleanComponent(system_, true, 0);
            pressing_ = true;
            releaseAt_ = now + 150'000'000ull;
            --pending_;
            log("Botón de sistema pulsado (abrir/cerrar el dashboard)");
        }
    }
    void press() { ++pending_; }

private:
    uint32_t id_ = k_unTrackedDeviceIndexInvalid;
    VRInputComponentHandle_t system_ = k_ulInvalidInputComponentHandle;
    bool pressing_ = false;
    int pending_ = 0;
    uint64_t releaseAt_ = 0, nextAllowed_ = 0;
};

// -------------------------------------------------------------------------------------------------
// Mano por cámara (app "Seguimiento de manos", windows/hand-tracking): recibe por UDP 127.0.0.1:47721 la punta del
// índice y la pinza, y los presenta a SteamVR como un mando de mano derecha.
//   · Se añade a SteamVR con el primer paquete: sin la app de manos no aparece ningún mando nuevo.
//   · Se presenta como un mando de Vive (perfil de entrada y modelo que trae SteamVR): así SteamVR Home, el dashboard y
//     los juegos ya tienen asignaciones para él.
//   · Posición: la cámara del notebook está fija delante de ti, así que la imagen se proyecta en un plano fijo delante
//     de la cabeza (no gira con ella). Orientación: el rayo va del ojo a la punta del dedo, así que apuntas a lo que tapa tu
//     índice. Pinza = gatillo (a fondo con pinza, suelto sin ella).
class HandController final : public ITrackedDeviceServerDriver {
public:
    static constexpr uint16_t kPort = 47721;

    struct Sample {
        bool present = false;
        float x = 0.5f, y = 0.5f;   // 0..1 desde tu punto de vista
        bool pinch = false;
        float strength = 0.0f;
        uint64_t ns = 0;
    };

    EVRInitError Activate(uint32_t objectId) override {
        id_ = objectId;
        const PropertyContainerHandle_t p = VRProperties()->TrackedDeviceToPropertyContainer(id_);
        VRProperties()->SetStringProperty(p, Prop_ModelNumber_String, "Cardboard Racing VR Hand");
        VRProperties()->SetStringProperty(p, Prop_ManufacturerName_String, "Cardboard Racing VR");
        VRProperties()->SetStringProperty(p, Prop_TrackingSystemName_String, "cardboardracing");
        VRProperties()->SetStringProperty(p, Prop_SerialNumber_String, "CRVR-HAND-R");
        VRProperties()->SetStringProperty(p, Prop_ControllerType_String, "vive_controller");
        VRProperties()->SetStringProperty(p, Prop_InputProfilePath_String, "{htc}/input/vive_controller_profile.json");
        VRProperties()->SetStringProperty(p, Prop_RenderModelName_String, "vr_controller_vive_1_5");
        VRProperties()->SetInt32Property(p, Prop_ControllerRoleHint_Int32, TrackedControllerRole_RightHand);
        VRProperties()->SetInt32Property(p, Prop_DeviceClass_Int32, TrackedDeviceClass_Controller);
        VRProperties()->SetBoolProperty(p, Prop_DeviceProvidesBatteryStatus_Bool, false);
        VRProperties()->SetBoolProperty(p, Prop_WillDriftInYaw_Bool, false);
        auto& in = *VRDriverInput();
        in.CreateBooleanComponent(p, "/input/system/click", &system_);
        in.CreateBooleanComponent(p, "/input/application_menu/click", &menu_);
        in.CreateBooleanComponent(p, "/input/grip/click", &grip_);
        in.CreateBooleanComponent(p, "/input/trigger/click", &triggerClick_);
        in.CreateScalarComponent(p, "/input/trigger/value", &triggerValue_, VRScalarType_Absolute, VRScalarUnits_NormalizedOneSided);
        in.CreateScalarComponent(p, "/input/trackpad/x", &padX_, VRScalarType_Absolute, VRScalarUnits_NormalizedTwoSided);
        in.CreateScalarComponent(p, "/input/trackpad/y", &padY_, VRScalarType_Absolute, VRScalarUnits_NormalizedTwoSided);
        in.CreateBooleanComponent(p, "/input/trackpad/click", &padClick_);
        in.CreateBooleanComponent(p, "/input/trackpad/touch", &padTouch_);
        in.CreateHapticComponent(p, "/output/haptic", &haptic_);
        log("Mano por cámara activada como mando derecho");
        return VRInitError_None;
    }
    void Deactivate() override { id_ = k_unTrackedDeviceIndexInvalid; }
    void EnterStandby() override {}
    void* GetComponent(const char*) override { return nullptr; }
    void DebugRequest(const char*, char* r, uint32_t n) override { if (n) r[0] = 0; }
    DriverPose_t GetPose() override { return pose(last_, nowNs(), head_); }

    // RunFrame: aplica la última muestra. head: posición actual de la cabeza (origen del rayo).
    void update(const Sample& s, uint64_t now, const HeadPosition::Vec& head) {
        if (id_ == k_unTrackedDeviceIndexInvalid) return;
        last_ = s;
        head_ = head;
        const DriverPose_t dp = pose(s, now, head);
        VRServerDriverHost()->TrackedDevicePoseUpdated(id_, dp, sizeof dp);
        const bool live = dp.poseIsValid;
        const bool click = live && s.pinch;
        // Gatillo a fondo con pinza y suelto sin ella. Nada intermedio: los perfiles de SteamVR derivan el clic del valor
        // con sus propios umbrales (el legado lo suelta por debajo de 0,05), así que un valor a medias dejaría el
        // gatillo pulsado o haría clic por su cuenta (comprobado con crvr_devices).
        const float value = click ? 1.0f : 0.0f;
        VRDriverInput()->UpdateScalarComponent(triggerValue_, value, 0);
        if (click != clicked_) {
            VRDriverInput()->UpdateBooleanComponent(triggerClick_, click, 0);
            clicked_ = click;
        }
    }

private:
    static HmdQuaternion_t quatMul(const HmdQuaternion_t& a, const HmdQuaternion_t& b) {
        return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
    }
    static DriverPose_t pose(const Sample& s, uint64_t now, const HeadPosition::Vec& head) {
        DriverPose_t dp{};
        dp.deviceIsConnected = true;
        dp.qWorldFromDriverRotation = dp.qDriverFromHeadRotation = dp.qRotation = HmdQuaternion_t{1, 0, 0, 0};
        // Sin mano o sin datos recientes (la app de manos se cerró): el mando desaparece de la escena.
        if (!s.present || s.ns == 0 || now - s.ns > 400'000'000ull) {
            dp.poseIsValid = false;
            dp.result = TrackingResult_Running_OutOfRange;
            return dp;
        }
        // Plano de la cámara delante de la posición de referencia de la cabeza (el origen): 70 × 45 cm a 45 cm de
        // distancia, con el centro 20 cm por debajo de los ojos, donde suele estar la mano sobre la mesa. Es fijo en el
        // mundo, como la cámara: si te inclinas, la mano no se mueve.
        const double px = (s.x - 0.5) * 0.70, py = -0.20 - (s.y - 0.5) * 0.45, pz = -0.45;
        dp.vecPosition[0] = px;
        dp.vecPosition[1] = py;
        dp.vecPosition[2] = pz;
        // Rayo desde la cabeza (su posición actual si la sigue la cámara) hasta la punta del dedo.
        const double rx = px - head.x, ry = py - head.y, rz = pz - head.z;
        const double len = std::max(1e-3, std::sqrt(rx * rx + ry * ry + rz * rz));
        const double fx = rx / len, fy = ry / len, fz = rz / len;
        const double yaw = std::atan2(-fx, -fz), pitch = std::asin(fy);   // −Z del mando apunta a lo largo del rayo
        const HmdQuaternion_t qy{std::cos(yaw / 2), 0, std::sin(yaw / 2), 0};
        const HmdQuaternion_t qp{std::cos(pitch / 2), std::sin(pitch / 2), 0, 0};
        dp.qRotation = quatMul(qy, qp);
        dp.poseIsValid = true;
        dp.result = TrackingResult_Running_OK;
        return dp;
    }

    uint32_t id_ = k_unTrackedDeviceIndexInvalid;
    VRInputComponentHandle_t system_ = k_ulInvalidInputComponentHandle, menu_ = k_ulInvalidInputComponentHandle,
                             grip_ = k_ulInvalidInputComponentHandle, triggerClick_ = k_ulInvalidInputComponentHandle,
                             triggerValue_ = k_ulInvalidInputComponentHandle, padX_ = k_ulInvalidInputComponentHandle,
                             padY_ = k_ulInvalidInputComponentHandle, padClick_ = k_ulInvalidInputComponentHandle,
                             padTouch_ = k_ulInvalidInputComponentHandle, haptic_ = k_ulInvalidInputComponentHandle;
    Sample last_;
    HeadPosition::Vec head_;
    bool clicked_ = false;
};

// Receptor UDP de la app de seguimiento (hilo propio). Mensajes "hands": solo los campos de la mano principal.
// Mensajes "head": posición de la cabeza, que pasa a HeadPosition.
class HandReceiver {
public:
    ~HandReceiver() { stop(); }
    void start(HeadPosition* head) {
        head_ = head;
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return;
        wsa_ = true;
        sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock_ == INVALID_SOCKET) return;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(HandController::kPort);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(sock_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
            log("Mano por cámara: no se pudo abrir UDP 127.0.0.1:" + std::to_string(HandController::kPort) + " (¿ocupado?)");
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
            return;
        }
        DWORD timeout = 200;
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
        running_ = true;
        thread_ = std::thread([this] { loop(); });
    }
    void stop() {
        running_ = false;
        if (sock_ != INVALID_SOCKET) closesocket(sock_);
        sock_ = INVALID_SOCKET;
        if (thread_.joinable()) thread_.join();
        if (wsa_) WSACleanup();
        wsa_ = false;
    }
    HandController::Sample latest() {
        std::lock_guard lock(m_);
        return sample_;
    }
    bool everReceived() const { return received_; }

private:
    // Busca "clave": y devuelve el puntero al valor (primera aparición = nivel superior, que va antes de "hands").
    static const char* field(const char* s, const char* key) {
        const char* p = std::strstr(s, key);
        return p ? p + std::strlen(key) : nullptr;
    }
    void loop() {
        char buf[65536];
        while (running_) {
            const int n = recv(sock_, buf, sizeof buf - 1, 0);
            if (n <= 0) continue;
            buf[n] = 0;
            if (std::strstr(buf, "\"type\":\"head\"")) {
                parseHead(buf);
                continue;
            }
            if (!std::strstr(buf, "\"type\":\"hands\"")) continue;
            HandController::Sample s;
            s.ns = nowNs();
            const char* tip = field(buf, "\"indexTip\":");
            const char* hands = std::strstr(buf, "\"hands\":");
            if (tip && (!hands || tip < hands) && std::strncmp(tip, "null", 4) != 0) {
                const char* x = field(tip, "\"x\":");
                const char* y = field(tip, "\"y\":");
                if (x && y) {
                    s.present = true;
                    s.x = static_cast<float>(std::atof(x));
                    s.y = static_cast<float>(std::atof(y));
                }
            }
            if (const char* p = field(buf, "\"pinch\":")) s.pinch = std::strncmp(p, "true", 4) == 0;
            if (const char* p = field(buf, "\"pinchStrength\":")) s.strength = static_cast<float>(std::atof(p));
            {
                std::lock_guard lock(m_);
                sample_ = s;
            }
            if (!received_) log("Mano por cámara: recibiendo datos de la app de manos");
            received_ = true;
        }
    }
    // {"type":"head",…,"present":true,"x":…,"y":…,"z":…,"zero":N,…} (objeto plano: la primera aparición es la buena).
    void parseHead(const char* buf) {
        if (!head_) return;
        const char* pr = field(buf, "\"present\":");
        const char* x = field(buf, "\"x\":");
        const char* y = field(buf, "\"y\":");
        const char* z = field(buf, "\"z\":");
        const char* zero = field(buf, "\"zero\":");
        const bool present = pr && std::strncmp(pr, "true", 4) == 0 && x && y && z;
        HeadPosition::Vec v;
        if (present) v = {std::atof(x), std::atof(y), std::atof(z)};
        head_->push(present, v, zero ? static_cast<uint32_t>(std::strtoul(zero, nullptr, 10)) : 0, nowNs());
        if (!headReceived_) log("Posición de la cabeza: recibiendo datos de la cámara");
        headReceived_ = true;
    }

    HeadPosition* head_ = nullptr;
    bool headReceived_ = false;
    bool wsa_ = false;
    SOCKET sock_ = INVALID_SOCKET;
    std::atomic<bool> running_{false};
    std::atomic<bool> received_{false};
    std::thread thread_;
    std::mutex m_;
    HandController::Sample sample_;
};

// -------------------------------------------------------------------------------------------------
class Provider final : public IServerTrackedDeviceProvider {
public:
    EVRInitError Init(IVRDriverContext* ctx) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(ctx);
        std::string err;
        // El host debe estar en marcha: es quien publica la configuración del visor.
        for (int i = 0; i < 20 && !shm_.open(&err); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!shm_.valid()) {
            std::string why;
            if (!launchHost(&why)) {
                log("No se encontró el host (" + err + ") y no se pudo abrir: " + why + ".");
                return VRInitError_Init_HmdNotFound;
            }
            // La app tarda unos segundos en abrir el servidor y publicar la configuración del visor.
            for (int i = 0; i < 200 && !shm_.open(&err); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!shm_.valid()) {
                log("La app se abrió pero no publicó el IPC en 20 s (" + err + ").");
                return VRInitError_Init_HmdNotFound;
            }
            // Secuencia 0 = la app aún no ha publicado la configuración (lo hace cada segundo con el servidor en marcha).
            for (int i = 0; i < 100 && shm_->configSeq.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            log(shm_->configSeq.load() != 0 ? "Host abierto por el driver: IPC y configuración listos"
                                             : "Host abierto por el driver, pero sin configuración del visor: se usan valores por defecto");
        }
        shm_->driverPid = GetCurrentProcessId();
        std::snprintf(shm_->driverStatus, sizeof shm_->driverStatus, "driver cargado en vrserver (pid %lu)", GetCurrentProcessId());
        hmd_ = std::make_unique<Hmd>(shm_, &head_);
        if (!VRServerDriverHost()->TrackedDeviceAdded("CRVR-HMD-0001", TrackedDeviceClass_HMD, hmd_.get())) {
            log("TrackedDeviceAdded falló");
            return VRInitError_Driver_Failed;
        }
        remote_ = std::make_unique<Remote>();
        if (!VRServerDriverHost()->TrackedDeviceAdded("CRVR-REMOTE-0001", TrackedDeviceClass_Controller, remote_.get()))
            log("No se pudo añadir el mando virtual");
        ipc::Config c;
        autoClose_ = ipc::seqRead(shm_->configSeq, shm_->config, c) && c.autoCloseDashboard != 0;
        startNs_ = nowNs();
        lastRequests_ = shm_->systemButtonRequests.load();
        lastRecenter_ = shm_->recenterCount.load();
        handRx_.start(&head_);
        log("Driver iniciado");
        return VRInitError_None;
    }
    void Cleanup() override {
        handRx_.stop();
        if (shm_.valid()) {
            shm_->driverPid = 0;
            std::snprintf(shm_->driverStatus, sizeof shm_->driverStatus, "driver detenido");
        }
        hmd_.reset();
        remote_.reset();
        shm_.close();
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }
    const char* const* GetInterfaceVersions() override { return k_InterfaceVersions; }
    void RunFrame() override {
        const uint64_t now = nowNs();
        if (shm_.valid()) {
            shm_->driverHeartbeatNs = now;
            const uint32_t r = shm_->systemButtonRequests.load();
            if (remote_) for (; lastRequests_ != r; ++lastRequests_) remote_->press();
            // Recentrado (teléfono, volante o PC): la posición actual de la cabeza pasa a ser el cero.
            const uint32_t rc = shm_->recenterCount.load();
            if (rc != lastRecenter_) {
                lastRecenter_ = rc;
                head_.rezero();
                log("Recentrado: la posición de la cabeza vuelve a cero");
            }
            // "Puesto" = teléfono conectado y host vivo (latido de hace menos de 2 s).
            const uint64_t hb = shm_->hostHeartbeatNs.load();
            const bool hostAlive = hb != 0 && (now <= hb || now - hb < 2'000'000'000ull);
            if (hmd_) hmd_->updateProximity(hostAlive && shm_->phoneConnected.load() != 0);
            if (hmd_ && ++ipdCheck_ % 45 == 0) {
                ipc::Config c;
                if (shm_->configSeq.load() != 0 && ipc::seqRead(shm_->configSeq, shm_->config, c)) hmd_->updateIpd(c.ipdMeters);
            }
        }
        VREvent_t e;
        while (VRServerDriverHost()->PollNextEvent(&e, sizeof e)) {
            // SteamVR abre el dashboard al arrancar: se cierra una vez cuando el compositor ya está en marcha.
            if (e.eventType == VREvent_DashboardActivated && autoClose_ && !autoClosed_ && remote_) {
                autoClosed_ = true;
                remote_->press();
                log("Dashboard abierto al arrancar: se cierra con el mando virtual");
            }
        }
        // Respaldo por si el evento no llega al driver: una pulsación a los 12 s del arranque.
        if (autoClose_ && !autoClosed_ && remote_ && now - startNs_ > 12'000'000'000ull) {
            autoClosed_ = true;
            remote_->press();
            log("Cierre automático del dashboard (por tiempo)");
        }
        if (remote_) remote_->update(now);
        // Mano por cámara: el mando aparece con el primer paquete de la app de manos.
        if (!hand_ && handRx_.everReceived()) {
            hand_ = std::make_unique<HandController>();
            if (!VRServerDriverHost()->TrackedDeviceAdded("CRVR-HAND-R", TrackedDeviceClass_Controller, hand_.get())) {
                log("No se pudo añadir el mando de mano");
                handRx_.stop();
            }
        }
        if (hand_) hand_->update(handRx_.latest(), now, head_.peek());
    }
    // El teléfono no tiene sensor de proximidad y puede estar quieto (en la mesa o con la cabeza muy estable): sin esto
    // SteamVR entra en reposo, apaga la "pantalla" (frames negros) y baja el compositor a ~10 fps.
    bool ShouldBlockStandbyMode() override { return true; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

private:
    ipc::Mapping shm_;
    HeadPosition head_;   // antes que hmd_: el hilo de poses del HMD la usa
    std::unique_ptr<Hmd> hmd_;
    std::unique_ptr<Remote> remote_;
    std::unique_ptr<HandController> hand_;
    HandReceiver handRx_;
    bool autoClose_ = false, autoClosed_ = false;
    uint64_t startNs_ = 0;
    uint32_t lastRequests_ = 0;
    uint32_t lastRecenter_ = 0;
    uint32_t ipdCheck_ = 0;
};

Provider g_provider;

}  // namespace
}  // namespace crvr::driver

extern "C" __declspec(dllexport) void* HmdDriverFactory(const char* interfaceName, int* returnCode) {
    if (std::strcmp(interfaceName, IServerTrackedDeviceProvider_Version) == 0) return &crvr::driver::g_provider;
    if (returnCode) *returnCode = VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
