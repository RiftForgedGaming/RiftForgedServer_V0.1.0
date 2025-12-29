// File: RiftCombat/src/RiftCombat.cpp
#include "include/RiftCombat/RiftCombat.hpp"
#include <algorithm>

namespace RF::Combat {

    void CombatLogic::Tick(float dt, const Config& cfg,
        ECS::StatsComponent& stats,
        ECS::CombatComponent& combat)
    {
        // 1. Update Timers
        if (combat.gcdRemainingS > 0.0f) {
            combat.gcdRemainingS = std::max(0.0f, combat.gcdRemainingS - dt);
        }

        combat.timeSinceHostileS += dt;

        // 2. State Transition: Auto-exit combat
        if (combat.state == ECS::CombatState::InCombat &&
            combat.timeSinceHostileS >= cfg.exitCombatTimeoutS)
        {
            combat.state = ECS::CombatState::OutOfCombat;
        }

        // 3. Regeneration
        if (stats.isAlive) {
            // --- HP Regen ---
            float hpRate = (combat.state == ECS::CombatState::InCombat) ? cfg.hpRegenIC : cfg.hpRegenOOC;

            // Add the new gain to the remainder buffer
            combat.hpRemainder += (float)stats.maxHealth * hpRate * dt;

            // Quantize: extract the whole number
            int32_t hpToGrant = (int32_t)combat.hpRemainder;
            if (hpToGrant > 0) {
                stats.health = std::min(stats.maxHealth, stats.health + hpToGrant);
                combat.hpRemainder -= (float)hpToGrant; // Keep the fraction for next tick
            }

            // --- Will Regen ---
            combat.willRemainder += (float)stats.maxWill * cfg.willRegen * dt;

            int32_t willToGrant = (int32_t)combat.willRemainder;
            if (willToGrant > 0) {
                stats.will = std::min(stats.maxWill, stats.will + willToGrant);
                combat.willRemainder -= (float)willToGrant;
            }
        }
    }

    void CombatLogic::EnterCombat(ECS::CombatComponent& combat) {
        combat.state = ECS::CombatState::InCombat;
        combat.timeSinceHostileS = 0.0f;
    }

    void CombatLogic::OnAttackCommand(ECS::CombatComponent& actor, bool viableTarget) {
        if (viableTarget && !actor.inSafezone) {
            EnterCombat(actor);
        }
    }

    void CombatLogic::ProcessHit(const Config& cfg,
        ECS::StatsComponent& attackerStats, ECS::CombatComponent& attackerCombat,
        ECS::StatsComponent& defenderStats, ECS::CombatComponent& defenderCombat)
    {
        // Attacker gains Will on hit
        float selfGain = (float)attackerStats.maxWill * cfg.onHitWillSelfMaxFrac;
        float stealGain = (float)defenderStats.maxWill * cfg.onHitWillTargetMaxFrac;

        attackerStats.will = std::min(attackerStats.maxWill, attackerStats.will + (int32_t)(selfGain + stealGain));

        // Defender loses Will (The "Will Break" path)
        defenderStats.will = std::max(0, defenderStats.will - (int32_t)stealGain);

        // Both enter/refresh combat state
        EnterCombat(attackerCombat);
        EnterCombat(defenderCombat);
    }

    void CombatLogic::ApplyDamage(const Config& cfg, float amount,
        ECS::StatsComponent& targetStats,
        ECS::CombatComponent& targetCombat)
    {
        if (amount <= 0.0f || !targetStats.isAlive) return;

        targetStats.health = std::max(0, targetStats.health - (int32_t)amount);
        if (targetStats.health == 0) targetStats.isAlive = false;

        EnterCombat(targetCombat);
    }

} // namespace RF::Combat