#pragma once
#include <cstdint>
#include <limits>
#include "include/RiftShared/Saves/Crafting/ParticlesSave.hpp"

namespace RF::Particles {

    inline std::uint32_t Get(const ParticlesSave& s, ParticleKind k) noexcept {
        return s.qty[static_cast<std::uint8_t>(k)];
    }

    inline void Add(ParticlesSave& s, ParticleKind k, std::uint32_t amount) noexcept {
        const auto i = static_cast<std::uint8_t>(k);
        const std::uint32_t cur = s.qty[i];

        // Saturating add (deterministic, avoids wrap).
        const std::uint32_t max = std::numeric_limits<std::uint32_t>::max();
        s.qty[i] = (max - cur < amount) ? max : (cur + amount);
    }

    inline bool TrySpend(ParticlesSave& s, ParticleKind k, std::uint32_t amount) noexcept {
        const auto i = static_cast<std::uint8_t>(k);
        const std::uint32_t cur = s.qty[i];
        if (cur < amount) return false;
        s.qty[i] = (cur - amount);
        return true;
    }

} // namespace RF::Particles
