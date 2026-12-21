#include "crvr/host/tracking_stats.h"

namespace crvr::host {

void TrackingStats::onPacket(uint32_t seq, bool checkSequence, uint64_t recvNs, uint64_t sampleNs,
                             std::optional<double> latencyMs) {
    ++packets_;
    if (checkSequence) {
        if (haveSeq_) {
            const uint32_t expected = lastSeq_ + 1;
            if (seq == expected) {
                lastSeq_ = seq;
            } else if (static_cast<int32_t>(seq - expected) > 0) {
                const uint32_t gap = seq - expected;
                if (gap < 100'000) lost_ += gap;
                lastSeq_ = seq;
            } else {
                ++outOfOrder_;
            }
        } else {
            haveSeq_ = true;
            lastSeq_ = seq;
        }
    }
    if (lastRecvNs_ != 0 && recvNs >= lastRecvNs_) {
        const float gapMs = static_cast<float>(recvNs - lastRecvNs_) / 1e6f;
        arrival_.add(gapMs);
        if (gapMs > windowMaxGapMs_) windowMaxGapMs_ = gapMs;
    }
    lastRecvNs_ = recvNs;
    if (lastSampleNs_ != 0 && sampleNs > lastSampleNs_) {
        sampleInterval_.add(static_cast<float>(sampleNs - lastSampleNs_) / 1e6f);
    }
    lastSampleNs_ = sampleNs;
    if (latencyMs) {
        latency_.add(static_cast<float>(*latencyMs));
        windowLatency_.add(static_cast<float>(*latencyMs));
    }
    if (rate_.add(recvNs)) {
        rateHistory_.push(rate_.rate());
        latencyHistory_.push(windowLatency_.summary().p50);
        windowLatency_.clear();
        lastMaxGapMs_ = windowMaxGapMs_;
        windowMaxGapMs_ = 0;
    }
}

void TrackingStats::tick(uint64_t nowNs) {
    // Si dejan de llegar paquetes, la tasa debe caer a 0 en vez de quedarse con el último valor.
    if (rate_.roll(nowNs)) {
        rateHistory_.push(rate_.rate());
        latencyHistory_.push(windowLatency_.summary().p50);
        windowLatency_.clear();
        lastMaxGapMs_ = windowMaxGapMs_;
        windowMaxGapMs_ = 0;
    }
}

TrackingStatsSnapshot TrackingStats::snapshot() const {
    TrackingStatsSnapshot s;
    s.packets = packets_;
    s.lost = lost_;
    s.outOfOrder = outOfOrder_;
    s.rateHz = rate_.rate();
    s.latencyMs = latency_.summary();
    s.arrivalIntervalMs = arrival_.summary();
    s.sampleIntervalMs = sampleInterval_.summary();
    s.maxArrivalGapMs = lastMaxGapMs_;
    s.rateHistory = rateHistory_.ordered();
    s.latencyHistory = latencyHistory_.ordered();
    return s;
}

void TrackingStats::reset() { *this = TrackingStats{}; }

}  // namespace crvr::host
