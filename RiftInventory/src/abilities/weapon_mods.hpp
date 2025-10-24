// RiftForged weapon_mods.hpp
#pragma once
#include "../inventory/weapon_profile.hpp"

namespace RiftAbilities {

    // Example: coefficients for SolarBurst (purely illustrative)
    struct SolarBurstCoeffs {
        // scale knobs abilities can read
        float radiusMul = 1.0f;
        float knockbackMul = 1.0f;
        float willCostMul = 1.0f;
        float gcdMul = 1.0f; // global-cooldown multiplier (≈ haste interaction)
        bool  deliverAsProjectile = false; // if you ever want ranged-delivery variant
    };

    // Policy: map weapon style -> coeffs.
    // Keep this *deterministic & data-only* for easy tuning later (JSON/DB).
    inline SolarBurstCoeffs ComputeSolarBurstCoeffs(const RF::Inv::WeaponProfile& wp) {
        SolarBurstCoeffs c{};
        // Base: weapon flats lightly influence the skill
        c.knockbackMul *= (1.0f + (wp.flatPower * 0.02f));   // +2% per flat power
        c.gcdMul *= (1.0f - (wp.flatHaste * 0.01f));   // haste reduces GCD

        // Style-specific spices
        if (wp.isRanged) {
            // Bow / Gun: slightly larger radius but lower raw KB; option to travel as projectile
            c.radiusMul *= 1.10f;
            c.knockbackMul *= 0.90f;
            c.deliverAsProjectile = true; // if you choose to branch delivery in the ability
        }
        else {
            // Melee: tighter but more force
            c.radiusMul *= 0.95f;
            c.knockbackMul *= 1.10f;
        }

        // Dual-wield melee could trade radius for speed
        if (wp.dualWield && !wp.isRanged) {
            c.radiusMul *= 0.92f;
            c.gcdMul *= 0.90f;
        }
        return c;
    }

} // namespace RiftAbilities
