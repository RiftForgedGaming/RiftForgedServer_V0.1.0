#pragma once
#include <cstdint>

namespace RF {

    // Stable “currency kinds”. These are part of the persistence contract.
    enum class ParticleKind : std::uint8_t {
        SOL = 0,
        VER,
        GLA,
        RIF,
        VOI,
        VAE,
        UMB,

        Count
    };

    static constexpr std::uint8_t kParticleKindCount =
        static_cast<std::uint8_t>(ParticleKind::Count);

} // namespace RF
