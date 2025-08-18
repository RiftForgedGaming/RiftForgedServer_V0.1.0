#pragma once
// RiftRateLimiter — simple token‑bucket with burst, header‑only
// Namespace: RiftNet::Util
// Usage: RiftRateLimiter rl(200 /*tokens/sec*/, 100 /*burst*/);
//        if (rl.consume()) { /* accept packet */ } else { /* drop */ }

#include <cstdint>
#include <chrono>
#include <algorithm>

namespace RiftNet::Util {

    class RiftRateLimiter {
    public:
        using clock = std::chrono::steady_clock;

        // Construct with a rate (tokens per second) and a burst capacity (max tokens).
        // If burst==0, we default it to the rate to allow one second of burst.
        explicit RiftRateLimiter(uint32_t tokens_per_sec = 0, uint32_t burst = 0)
            : rate_(tokens_per_sec),
            capacity_(burst ? static_cast<double>(burst) : static_cast<double>(tokens_per_sec)),
            tokens_(capacity_),
            last_(clock::now()) {
        }

        // Primary API expected by server call site
        // Attempt to consume `n` tokens (default 1). Returns true if allowed.
        bool consume(uint32_t n = 1) {
            refill();
            if (tokens_ >= static_cast<double>(n)) {
                tokens_ -= static_cast<double>(n);
                return true;
            }
            return false;
        }

        // Friendly aliases for other call‑sites you might have
        bool try_consume(uint32_t n = 1) { return consume(n); }
        bool allow() { return consume(1); }

        // Adjustments
        void set_rate(uint32_t tokens_per_sec) { rate_ = tokens_per_sec; }
        void set_burst(uint32_t burst) {
            capacity_ = static_cast<double>(burst);
            if (capacity_ <= 0.0) capacity_ = static_cast<double>(rate_);
            tokens_ = (std::min)(tokens_, capacity_);
        }
        void reset_full() { tokens_ = capacity_; last_ = clock::now(); }

        // Introspection (optional)
        uint32_t rate() const { return rate_; }
        uint32_t burst() const { return static_cast<uint32_t>(capacity_); }

    private:
        void refill() {
            if (rate_ == 0) { tokens_ = 0.0; last_ = clock::now(); return; }
            const auto now = clock::now();
            const double elapsed_us = static_cast<double>(
                std::chrono::duration_cast<std::chrono::microseconds>(now - last_).count());
            if (elapsed_us <= 0.0) { last_ = now; return; }
            const double add = (static_cast<double>(rate_) * elapsed_us) / 1'000'000.0; // tokens
            tokens_ = (std::min)(capacity_, tokens_ + add);
            last_ = now;
        }

        uint32_t rate_ = 0;       // tokens per second
        double   capacity_ = 0.0; // bucket size (tokens)
        double   tokens_ = 0.0;   // current tokens (can be fractional)
        clock::time_point last_{}; // last refill timestamp
    };

} // namespace RiftNet::Util
