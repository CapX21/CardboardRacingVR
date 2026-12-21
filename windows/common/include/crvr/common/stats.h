#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace crvr {

struct Summary {
    size_t count = 0;
    float mean = 0, p50 = 0, p95 = 0, p99 = 0, max = 0;
};

// Ventana circular de muestras con percentiles bajo demanda.
class RollingSamples {
public:
    explicit RollingSamples(size_t capacity = 2000) : buf_(capacity) {}

    void add(float v) {
        buf_[next_] = v;
        next_ = (next_ + 1) % buf_.size();
        count_ = std::min(count_ + 1, buf_.size());
    }

    void clear() {
        next_ = 0;
        count_ = 0;
    }

    size_t size() const { return count_; }

    Summary summary() const {
        Summary s;
        s.count = count_;
        if (count_ == 0) return s;
        std::vector<float> v(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(count_));
        double sum = 0;
        for (float x : v) sum += x;
        s.mean = static_cast<float>(sum / static_cast<double>(v.size()));
        std::sort(v.begin(), v.end());
        auto pct = [&](double p) { return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size() - 1) + 0.5))]; };
        s.p50 = pct(0.50);
        s.p95 = pct(0.95);
        s.p99 = pct(0.99);
        s.max = v.back();
        return s;
    }

private:
    std::vector<float> buf_;
    size_t next_ = 0;
    size_t count_ = 0;
};

// Historial de longitud fija para gráficas (orden cronológico al leer).
template <size_t N>
class History {
public:
    void push(float v) {
        data_[next_] = v;
        next_ = (next_ + 1) % N;
        count_ = std::min(count_ + 1, N);
    }
    size_t size() const { return count_; }
    std::vector<float> ordered() const {
        std::vector<float> out;
        out.reserve(count_);
        const size_t start = (next_ + N - count_) % N;
        for (size_t i = 0; i < count_; ++i) out.push_back(data_[(start + i) % N]);
        return out;
    }

private:
    std::array<float, N> data_{};
    size_t next_ = 0;
    size_t count_ = 0;
};

// Cuenta eventos en ventanas de 1 s (tiempo en ns).
class RateCounter {
public:
    // Devuelve true cuando se cierra una ventana (rate() cambia).
    bool add(uint64_t nowNs) {
        ++inWindow_;
        return roll(nowNs);
    }
    bool roll(uint64_t nowNs) {
        if (windowStart_ == 0) windowStart_ = nowNs;
        if (nowNs - windowStart_ >= 1'000'000'000ull) {
            const double secs = static_cast<double>(nowNs - windowStart_) / 1e9;
            rate_ = static_cast<float>(static_cast<double>(inWindow_) / secs);
            inWindow_ = 0;
            windowStart_ = nowNs;
            return true;
        }
        return false;
    }
    float rate() const { return rate_; }
    void reset() {
        windowStart_ = 0;
        inWindow_ = 0;
        rate_ = 0;
    }

private:
    uint64_t windowStart_ = 0;
    uint64_t inWindow_ = 0;
    float rate_ = 0;
};

}  // namespace crvr
