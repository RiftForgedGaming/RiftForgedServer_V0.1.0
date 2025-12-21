// RiftTypes/include/RiftShared/DetMath.hpp
#pragma once
#include "Math.hpp"

#include <cmath>
#include <cfloat>
#include <cstdint> // int64_t

namespace RF::Det {

    inline constexpr float kEpsLen2 = 1e-12f;
    inline constexpr float kNudgeEps = 1e-3f;
    inline constexpr float kQuantStep = 1.0f / 65536.0f;
    inline constexpr float kInvQuantStep = 65536.0f;

    inline bool IsFinite(float f) noexcept { return std::isfinite(f) != 0; }
    inline bool IsFinite3(const RF::Vec3& v) noexcept { return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z); }
    inline float LenSq(const RF::Vec3& v) noexcept { return (v.x * v.x) + (v.y * v.y) + (v.z * v.z); }

    // fenv-independent quantization with ties-to-even.
    inline float QuantizeF(float f) noexcept {
        if (!IsFinite(f)) return 0.0f;

        // Use double for stable rounding math.
        const double scaled = static_cast<double>(f) * static_cast<double>(kInvQuantStep);

        // If scaled is astronomically large, float already can't represent sub-integer steps reliably.
        // Returning f preserves determinism and avoids int64 overflow.
        constexpr double kMaxSafe = 9.0e15; // << 2^53 (~9e15). Good enough.
        if (!(scaled > -kMaxSafe && scaled < kMaxSafe)) return f;

        const double base = std::floor(scaled);
        const double frac = scaled - base;

        int64_t i = static_cast<int64_t>(base);

        if (frac > 0.5) {
            ++i;
        }
        else if (frac < 0.5) {
            // keep i
        }
        else {
            // Exactly half: ties-to-even.
            if ((i & 1LL) != 0) ++i;
        }

        return static_cast<float>(static_cast<double>(i) * static_cast<double>(kQuantStep));
    }

    inline RF::Vec3 QuantizeV(const RF::Vec3& v) noexcept {
        return RF::Vec3{ QuantizeF(v.x), QuantizeF(v.y), QuantizeF(v.z) };
    }

    inline bool NormalizeDir(RF::Vec3& ioDir) noexcept {
        if (!IsFinite3(ioDir)) return false;

        float l2 = LenSq(ioDir);
        if (!IsFinite(l2) || l2 <= kEpsLen2) return false;

        float invLen = 1.0f / std::sqrt(l2);
        RF::Vec3 d{ ioDir.x * invLen, ioDir.y * invLen, ioDir.z * invLen };
        if (!IsFinite3(d)) return false;

        d = QuantizeV(d);

        l2 = LenSq(d);
        if (!IsFinite(l2) || l2 <= kEpsLen2) return false;

        invLen = 1.0f / std::sqrt(l2);
        ioDir = RF::Vec3{ d.x * invLen, d.y * invLen, d.z * invLen };

        if (!IsFinite3(ioDir)) return false;
        ioDir = QuantizeV(ioDir);
        return true;
    }

} // namespace RF::Det
