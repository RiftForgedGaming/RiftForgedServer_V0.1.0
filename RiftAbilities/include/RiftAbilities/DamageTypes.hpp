// include/RiftAbilities/DamageTypes.hpp
#pragma once
#include <cstdint>
#include <array>
#include <string_view>
#include <algorithm> // for std::clamp if you want it

namespace RFAb {
    enum class School : uint8_t { Kinetic, Solar, Verdant, Glacial, Rift, Void, Aethereal, COUNT };

    [[nodiscard]] inline constexpr School from_json_key(std::string_view k) {
        // keep aliases so existing json continues to load
        if (k == "physical" || k == "kinetic") return School::Kinetic;
        if (k == "radiant" || k == "solar")   return School::Solar;
        if (k == "nature" || k == "verdant") return School::Verdant;
        if (k == "frost" || k == "glacial") return School::Glacial;
        if (k == "shock" || k == "rift")    return School::Rift;
        if (k == "void")                   return School::Void;
        if (k == "aether" || k == "aethereal")return School::Aethereal;
        return School::Kinetic;
    }

    using Vec = std::array<float, static_cast<size_t>(School::COUNT)>;

    struct Bundle {
        Vec s{}; // additive breakdown; e.g. 0.5 kinetic + 0.5 radiant
    };

    struct Mitigation {
        float drKinetic = 0.f; // 0..1 (pre-resists)
        Vec   res{};          // 0..1 per school (Kinetic entry unused, but harmless)
    };

    // Applies DR and resists to the bundle, returns remaining fraction of incoming.
    // If you usually multiply by base_scalar outside, keep doing that.
    [[nodiscard]] inline float apply(const Bundle& b, const Mitigation& m) {
        float out = 0.f;
        for (size_t i = 0; i < static_cast<size_t>(School::COUNT); ++i) {
            const float v = b.s[i];
            if (v == 0.f) continue;
            if (i == static_cast<size_t>(School::Kinetic)) {
                const float dr = (m.drKinetic < 0.f ? 0.f : (m.drKinetic > 0.95f ? 0.95f : m.drKinetic));
                out += v * (1.f - dr);
            }
            else {
                float r = m.res[i];
                if (r < -0.95f) r = -0.95f;   // allow mild negative res (vulnerability) if you ever want it
                if (r > 0.95f) r = 0.95f;
                out += v * (1.f - r);
            }
        }
        return out;
    }

    // Helpers (optional, nice quality-of-life)
    [[nodiscard]] inline Bundle scaled(const Bundle& b, float scalar) {
        Bundle o{ b.s };
        for (auto& x : o.s) x *= scalar;
        return o;
    }
    [[nodiscard]] inline Bundle add(const Bundle& a, const Bundle& b) {
        Bundle o{};
        for (size_t i = 0; i < o.s.size(); ++i) o.s[i] = a.s[i] + b.s[i];
        return o;
    }
}
