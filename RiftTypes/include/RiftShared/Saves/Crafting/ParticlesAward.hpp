#pragma once
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Saves/Crafting/ParticlesSave.hpp"
#include "ParticleWallet.hpp"

namespace RF::Particles {

    // This is intentionally dumb: “award exactly what the drop system decided”.
    inline void AwardKillParticles(ParticlesSave& wallet, ParticleKind k, std::uint32_t amount) noexcept {
        Add(wallet, k, amount);
    }

} // namespace RF::Particles
