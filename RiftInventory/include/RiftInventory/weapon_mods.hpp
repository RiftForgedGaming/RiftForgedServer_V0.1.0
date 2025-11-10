#pragma once
#include "weapon_profile.hpp"

namespace RiftAbilities {

    struct SolarBurstCoeffs {
        float radiusMul = 1.0f;
        float knockbackMul = 1.0f;
        float willCostMul = 1.0f;
        float gcdMul = 1.0f;
        bool  deliverAsProjectile = false;
    };

    inline SolarBurstCoeffs ComputeSolarBurstCoeffs(const RF::Inv::WeaponProfile& wp) {
        SolarBurstCoeffs c{};
        c.knockbackMul *= (1.0f + (wp.flatPower * 0.02f));
        c.gcdMul *= (1.0f - (wp.flatHaste * 0.01f));

        if (wp.isRanged) {
            c.radiusMul *= 1.10f;
            c.knockbackMul *= 0.90f;
            c.deliverAsProjectile = true;
        }
        else {
            c.radiusMul *= 0.95f;
            c.knockbackMul *= 1.10f;
        }
        if (wp.dualWield && !wp.isRanged) {
            c.radiusMul *= 0.92f;
            c.gcdMul *= 0.90f;
        }
        return c;
    }

} // namespace RiftAbilities
