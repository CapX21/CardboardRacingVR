#include "adb_monitor.h"

#include <algorithm>
#include <chrono>
#include <format>

#include "crvr/common/log.h"
#include "crvr/common/process.h"
#include "crvr/protocol.h"

namespace crvr::app {

namespace {
constexpr const char* kPhoneActivity = "com.cardboardracing.vr/.MainActivity";
constexpr uint16_t kPorts[] = {proto::kPortControl, proto::kPortTracking, proto::kPortVideo};
}  // namespace

AdbMonitor::AdbMonitor() : thread_([this] { loop(); }) {}

AdbMonitor::~AdbMonitor() {
    stop_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void AdbMonitor::setReverseWanted(bool wanted) {
    if (reverseWanted_.exchange(wanted) != wanted) refreshNow();
}

void AdbMonitor::requestStartPhoneApp() {
    startAppRequested_ = true;
    refreshNow();
}

void AdbMonitor::refreshNow() {
    refresh_ = true;
    cv_.notify_all();
}

AdbStatus AdbMonitor::status() const {
    std::lock_guard lock(mtx_);
    return status_;
}

void AdbMonitor::loop() {
    while (!stop_) {
        tick();
        std::unique_lock lock(mtx_);
        cv_.wait_for(lock, std::chrono::seconds(2), [this] { return stop_.load() || refresh_.load(); });
        refresh_ = false;
    }
}

void AdbMonitor::tick() {
    if (!adb_) {
        if (const auto path = AdbClient::find()) {
            adb_.emplace(*path);
            logInfo("adb encontrado: {}", narrow(path->wstring()));
        } else {
            std::lock_guard lock(mtx_);
            status_ = {};
            status_.message = "No se encontró adb.exe (instala Android Platform-Tools)";
            return;
        }
    }
    std::string err;
    auto devices = adb_->devices(&err);
    const auto it = std::find_if(devices.begin(), devices.end(), [](const AdbDevice& d) { return d.state == "device"; });

    AdbStatus st;
    st.adbFound = true;
    st.adbPath = narrow(adb_->path().wstring());
    st.devices = devices;
    if (it == devices.end()) {
        reversedSerial_.clear();
        if (!err.empty()) st.message = "adb: " + err;
        else if (!devices.empty()) st.message = "Teléfono no autorizado: acepta la depuración USB en el teléfono";
        else st.message = "No hay ningún teléfono conectado por USB";
    } else {
        st.serial = it->serial;
        st.model = it->model;
        if (reverseWanted_) {
            const bool verify = ++ticksSinceVerify_ >= 5;  // cada ~10 s se comprueba que siga activo
            bool ok = reversedSerial_ == it->serial;
            if (ok && verify) {
                ticksSinceVerify_ = 0;
                const auto list = adb_->reverseList(it->serial);
                ok = std::all_of(std::begin(kPorts), std::end(kPorts), [&](uint16_t p) {
                    const auto needle = std::format("tcp:{} tcp:{}", p, p);
                    return std::any_of(list.begin(), list.end(), [&](const std::string& l) { return l.find(needle) != std::string::npos; });
                });
            }
            if (!ok) {
                ok = true;
                for (uint16_t p : kPorts) {
                    if (!adb_->reverse(it->serial, p, p, &err)) {
                        ok = false;
                        st.message = std::format("adb reverse tcp:{} falló: {}", p, err);
                        logWarn("{}", st.message);
                        break;
                    }
                }
                if (ok) {
                    logInfo("adb reverse activo en {} ({})", it->model, it->serial);
                    reversedSerial_ = it->serial;
                    ticksSinceVerify_ = 0;
                } else {
                    reversedSerial_.clear();
                }
            }
            st.reverseOk = ok;
            if (ok) st.message = "USB listo: adb reverse activo";
        } else {
            st.message = "Teléfono detectado";
        }
        if (startAppRequested_.exchange(false)) {
            if (adb_->startActivity(it->serial, kPhoneActivity, &err)) logInfo("App del teléfono lanzada por adb");
            else logWarn("No se pudo abrir la app del teléfono: {}", err);
        }
    }
    std::lock_guard lock(mtx_);
    status_ = std::move(st);
}

}  // namespace crvr::app
