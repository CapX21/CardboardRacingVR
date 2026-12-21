// IPC entre el driver de SteamVR (dentro de vrserver.exe) y el host (CardboardRacingVR.exe / crvr_probe).
// Memoria compartida con nombre + eventos. El host la crea; el driver la abre (y espera a que exista).
// Todo es POD de tamaño fijo; los campos que cambian en caliente se publican con un seqlock (contador impar =
// escritura en curso). Diseño: 02-arquitectura.md §5.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>

namespace crvr::ipc {

inline constexpr uint32_t kMagic = 0x43505243;  // "CRPC"
inline constexpr uint32_t kVersion = 3;  // 3: recenterCount (posición de la cabeza por cámara)
inline constexpr const wchar_t* kSharedMemoryName = L"Local\\CardboardRacingVR_IPC_v1";
inline constexpr const wchar_t* kPoseEventName = L"Local\\CRVR_PoseEvent";
inline constexpr const wchar_t* kFrameEventName = L"Local\\CRVR_FrameEvent";
inline constexpr uint32_t kFrameSlots = 3;

// Configuración del visor virtual (host → driver). El driver la lee al activarse el HMD.
struct Config {
    uint32_t eyeWidth = 1280;   // resolución recomendada por ojo
    uint32_t eyeHeight = 1440;
    uint32_t fps = 72;          // Prop_DisplayFrequency_Float
    float tan[2][4] = {{1, 1, 1, 1}, {1, 1, 1, 1}};  // por ojo: izquierda, derecha, arriba, abajo (positivas)
    float ipdMeters = 0.063f;
    float secondsFromVsyncToPhotons = 0.020f;
    uint64_t adapterLuid = 0;   // LUID de la GPU NVIDIA (para que el compositor use la misma)
    uint32_t autoCloseDashboard = 1;  // el mando virtual pulsa "sistema" una vez tras arrancar (SteamVR abre el dashboard)
};

struct Pose {
    float q[4] = {0, 0, 0, 1};  // cabeza → mundo, convención OpenVR
    uint64_t samplePhoneNs = 0; // instante de la muestra en el reloj del teléfono
    uint64_t samplePcNs = 0;    // mismo instante en el reloj del PC (QPC ns; 0 si aún no hay sincronización)
    uint32_t valid = 0;
};

// Ranura de frame (driver → host). La textura compartida (handle legado de DXGI, válido entre procesos) tiene
// keyed mutex: el driver escribe con la clave 0 y libera con 1; el host lee con la clave 1 y libera con 0.
struct FrameSlot {
    uint64_t sharedHandle = 0;
    uint32_t width = 0, height = 0;  // textura SBS completa
    uint32_t frameIndex = 0;
    float q[4] = {0, 0, 0, 1};       // orientación con la que se renderizó (mHmdPose)
    uint64_t poseSamplePhoneNs = 0;  // muestra de tracking que dio esa pose (0 = desconocida)
    uint64_t presentPcNs = 0;        // QPC ns del Present en el driver
};

struct Shared {
    uint32_t magic;
    uint32_t version;
    uint32_t hostPid;
    std::atomic<uint32_t> driverPid;
    std::atomic<uint64_t> hostHeartbeatNs;    // el host lo actualiza cada ~100 ms
    std::atomic<uint64_t> driverHeartbeatNs;  // el driver, en cada RunFrame
    std::atomic<uint32_t> phoneConnected;
    std::atomic<uint32_t> configSeq;          // seqlock de config
    Config config;
    std::atomic<uint32_t> poseSeq;            // seqlock de pose
    Pose pose;
    std::atomic<uint32_t> frameWrite;         // contador de frames publicados (ranura = frameWrite % kFrameSlots)
    FrameSlot slots[kFrameSlots];
    std::atomic<uint64_t> driverPresents;     // diagnóstico
    std::atomic<uint64_t> driverPoseUpdates;
    char driverStatus[128];                   // texto breve para la UI del host
    std::atomic<uint32_t> systemButtonRequests;  // host → driver: cada incremento = una pulsación del botón de sistema
    std::atomic<uint32_t> recenterCount;         // host → driver: cada incremento = el teléfono se recentró (reinicia la
                                                 // referencia de la posición de la cabeza por cámara)
};

// --- seqlock genérico ---
template <class T>
void seqWrite(std::atomic<uint32_t>& seq, T& dst, const T& src) {
    const uint32_t s = seq.load(std::memory_order_relaxed);
    seq.store(s + 1, std::memory_order_release);  // impar: escribiendo
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&dst, &src, sizeof(T));
    std::atomic_thread_fence(std::memory_order_release);
    seq.store(s + 2, std::memory_order_release);
}

template <class T>
bool seqRead(const std::atomic<uint32_t>& seq, const T& src, T& out, int tries = 100) {
    for (int i = 0; i < tries; ++i) {
        const uint32_t a = seq.load(std::memory_order_acquire);
        if (a & 1u) continue;
        std::memcpy(&out, &src, sizeof(T));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (seq.load(std::memory_order_acquire) == a) return true;
    }
    return false;
}

// Mapeo RAII de la memoria compartida y de los eventos.
class Mapping {
public:
    Mapping() = default;
    ~Mapping() { close(); }
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    // Host: crea (o reutiliza) la memoria y la inicializa.
    bool create(std::string* err) {
        close();
        mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), kSharedMemoryName);
        if (!mapping_) return fail(err, "CreateFileMapping");
        if (!mapView()) return fail(err, "MapViewOfFile");
        std::memset(static_cast<void*>(shared_), 0, sizeof(Shared));
        shared_->magic = kMagic;
        shared_->version = kVersion;
        shared_->hostPid = GetCurrentProcessId();
        new (&shared_->config) Config();
        new (&shared_->pose) Pose();
        poseEvent_ = CreateEventW(nullptr, FALSE, FALSE, kPoseEventName);
        frameEvent_ = CreateEventW(nullptr, FALSE, FALSE, kFrameEventName);
        if (!poseEvent_ || !frameEvent_) return fail(err, "CreateEvent");
        return true;
    }

    // Driver: abre la memoria si el host la creó. false si aún no existe o la versión no coincide.
    bool open(std::string* err) {
        close();
        mapping_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, kSharedMemoryName);
        if (!mapping_) return fail(err, "el host no está en marcha");
        if (!mapView()) return fail(err, "MapViewOfFile");
        if (shared_->magic != kMagic || shared_->version != kVersion) return fail(err, "versión de IPC distinta");
        poseEvent_ = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, kPoseEventName);
        frameEvent_ = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, kFrameEventName);
        if (!poseEvent_ || !frameEvent_) return fail(err, "OpenEvent");
        return true;
    }

    void close() {
        if (shared_) UnmapViewOfFile(shared_);
        if (mapping_) CloseHandle(mapping_);
        if (poseEvent_) CloseHandle(poseEvent_);
        if (frameEvent_) CloseHandle(frameEvent_);
        shared_ = nullptr;
        mapping_ = poseEvent_ = frameEvent_ = nullptr;
    }

    bool valid() const { return shared_ != nullptr; }
    Shared* operator->() const { return shared_; }
    Shared* get() const { return shared_; }
    HANDLE poseEvent() const { return poseEvent_; }
    HANDLE frameEvent() const { return frameEvent_; }

private:
    bool mapView() {
        shared_ = static_cast<Shared*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
        return shared_ != nullptr;
    }
    bool fail(std::string* err, const char* what) {
        if (err) *err = std::string(what) + " (error " + std::to_string(GetLastError()) + ")";
        close();
        return false;
    }

    HANDLE mapping_ = nullptr;
    HANDLE poseEvent_ = nullptr;
    HANDLE frameEvent_ = nullptr;
    Shared* shared_ = nullptr;
};

}  // namespace crvr::ipc
