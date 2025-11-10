// include/RiftAbilities/DamageTypes.hpp  (non-invasive facade)
#pragma once
#include <cstdint>
#include <array>
#include <string_view>

namespace RFAb {
    enum class School : uint8_t { Kinetic, Solar, Verdant, Glacial, Rift, Void, Aethereal, COUNT };

    inline School from_json_key(std::string_view k) {
        if (k == "physical" || k == "kinetic") return School::Kinetic;
        if (k == "radiant" || k == "solar")   return School::Solar;
        if (k == "nature" || k == "verdant") return School::Verdant;
        if (k == "frost" || k == "glacial") return School::Glacial;
        if (k == "shock" || k == "rift")    return School::Rift;
        if (k == "void")                  return School::Void;
        if (k == "aether" || k == "aethereal")return School::Aethereal;
        return School::Kinetic;
    }

    struct Bundle { std::array<float, (size_t)School::COUNT> s{}; };
    struct Mitigation {
        float drKinetic = 0.f; // 0..1
        std::array<float, (size_t)School::COUNT> res{}; // 0..1 per school
    };

    inline float apply(const Bundle& b, const Mitigation& m) {
        float out = 0.f;
        for (size_t i = 0; i < (size_t)School::COUNT; i++) {
            float v = b.s[i]; if (!v) continue;
            if (i == (size_t)School::Kinetic) out += v * (1.f - std::min(m.drKinetic, 0.95f));
            else                            out += v * (1.f - std::min(m.res[i], 0.95f));
        }
        return out;
    }
}
