#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

namespace crvr::host {

struct ClockSyncState {
    bool valid = false;
    int64_t offsetNs = 0;   // reloj_teléfono − reloj_PC (de la muestra con menor RTT de la ventana)
    int64_t bestRttNs = 0;  // RTT de esa muestra
    int64_t lastRttNs = 0;
    size_t samples = 0;     // muestras en la ventana
};

// Estimación del desfase entre relojes al estilo NTP a partir de PING/PONG.
// t0 y t3 en reloj del PC; t1 y t2 en reloj del teléfono.
class ClockSync {
public:
    explicit ClockSync(uint64_t windowNs = 5'000'000'000ull) : windowNs_(windowNs) {}

    // Devuelve false si la muestra es incoherente (RTT negativo).
    bool addSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3);
    ClockSyncState state() const { return state_; }
    // Convierte un instante del reloj del teléfono al reloj del PC (requiere state().valid).
    uint64_t phoneToPc(uint64_t phoneNs) const {
        return static_cast<uint64_t>(static_cast<int64_t>(phoneNs) - state_.offsetNs);
    }
    // Inversa: instante del PC en el reloj del teléfono.
    uint64_t pcToPhone(uint64_t pcNs) const {
        return static_cast<uint64_t>(static_cast<int64_t>(pcNs) + state_.offsetNs);
    }
    void reset() {
        samples_.clear();
        state_ = {};
    }

private:
    struct Sample {
        uint64_t at;
        int64_t offset;
        int64_t rtt;
    };
    uint64_t windowNs_;
    std::deque<Sample> samples_;
    ClockSyncState state_;
};

}  // namespace crvr::host
