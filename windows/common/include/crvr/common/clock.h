#pragma once

#include <cstdint>

namespace crvr {

// Reloj monotónico del PC en nanosegundos (QueryPerformanceCounter).
uint64_t nowNs();

inline double nsToMs(int64_t ns) { return static_cast<double>(ns) / 1.0e6; }

}  // namespace crvr
