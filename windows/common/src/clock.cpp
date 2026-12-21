#include "crvr/common/clock.h"

#include <windows.h>

namespace crvr {

uint64_t nowNs() {
    static const uint64_t freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<uint64_t>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const uint64_t ticks = static_cast<uint64_t>(c.QuadPart);
    // Sin desbordamiento: parte entera de segundos + resto escalado.
    return (ticks / freq) * 1'000'000'000ull + ((ticks % freq) * 1'000'000'000ull) / freq;
}

}  // namespace crvr
