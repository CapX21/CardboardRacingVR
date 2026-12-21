#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "crvr/common/stats.h"

namespace crvr::host {

struct TrackingStatsSnapshot {
    uint64_t packets = 0;
    uint64_t lost = 0;          // huecos de secuencia (solo UDP)
    uint64_t outOfOrder = 0;
    float rateHz = 0;           // paquetes recibidos por segundo en el PC
    Summary latencyMs;          // muestra IMU (reloj teléfono) → recepción en el PC; requiere reloj sincronizado
    Summary arrivalIntervalMs;  // intervalo entre llegadas al PC
    Summary sampleIntervalMs;   // intervalo entre muestras en el teléfono
    float maxArrivalGapMs = 0;  // mayor hueco en la última ventana de 1 s
    std::vector<float> rateHistory;     // Hz por segundo (últimos 120 s)
    std::vector<float> latencyHistory;  // p50 por segundo (últimos 120 s)
};

class TrackingStats {
public:
    void onPacket(uint32_t seq, bool checkSequence, uint64_t recvNs, uint64_t sampleNs, std::optional<double> latencyMs);
    void tick(uint64_t nowNs);
    TrackingStatsSnapshot snapshot() const;
    void reset();

private:
    uint64_t packets_ = 0, lost_ = 0, outOfOrder_ = 0;
    bool haveSeq_ = false;
    uint32_t lastSeq_ = 0;
    uint64_t lastRecvNs_ = 0, lastSampleNs_ = 0;
    float windowMaxGapMs_ = 0, lastMaxGapMs_ = 0;
    RateCounter rate_;
    RollingSamples latency_{2000}, arrival_{2000}, sampleInterval_{2000};
    RollingSamples windowLatency_{1000};
    History<120> rateHistory_, latencyHistory_;
};

}  // namespace crvr::host
