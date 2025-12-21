#pragma once
#include <array>
#include <cstdint>
#include "include/RiftShared/Particles/ParticleKind.hpp"

namespace RF {

    // Persisted currency wallet; intentionally tuning-agnostic.
    struct ParticlesSave {
        // Optional: helps migrations if you ever reorder/add kinds.
        std::uint32_t epoch{ 1 };

        std::array<std::uint32_t, kParticleKindCount> qty{}; // default 0s
    };

} // namespace RF
