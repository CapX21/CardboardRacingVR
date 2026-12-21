#include "crvr/host/clock_sync.h"

namespace crvr::host {

bool ClockSync::addSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3) {
    const int64_t rtt = (static_cast<int64_t>(t3) - static_cast<int64_t>(t0)) -
                        (static_cast<int64_t>(t2) - static_cast<int64_t>(t1));
    if (rtt < 0 || t3 < t0) return false;
    // Promedio de los dos sentidos; se hace en dos mitades para evitar desbordar int64.
    const int64_t a = static_cast<int64_t>(t1) - static_cast<int64_t>(t0);
    const int64_t b = static_cast<int64_t>(t2) - static_cast<int64_t>(t3);
    const int64_t offset = a / 2 + b / 2 + (a % 2 + b % 2) / 2;

    samples_.push_back({t3, offset, rtt});
    while (!samples_.empty() && t3 - samples_.front().at > windowNs_) samples_.pop_front();

    const Sample* best = &samples_.front();
    for (const auto& s : samples_) {
        if (s.rtt < best->rtt) best = &s;
    }
    state_.valid = true;
    state_.offsetNs = best->offset;
    state_.bestRttNs = best->rtt;
    state_.lastRttNs = rtt;
    state_.samples = samples_.size();
    return true;
}

}  // namespace crvr::host
