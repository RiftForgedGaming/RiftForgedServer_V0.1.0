// File: RiftCombat/include/RiftCombat/RiftCombat.hpp
#pragma once
#include <cstdint>
#include "include/RiftECS/RiftComponents/Components.hpp"

namespace RF::Combat {

    struct Config {
        float exitCombatTimeoutS = 2.5f;
        float globalCooldownS = 0.5f;

        // Regen (Fraction of Max per second)
        float hpRegenOOC = 1.0f / 5.0f;  // 20% / sec
        float hpRegenIC = 1.0f / 15.0f; // ~6.6% / sec
        float willRegen = 1.0f / 4.0f;  // 25% / sec

        // Basic Attack Will Loop
        float onHitWillSelfMaxFrac = 0.04f; // 4% of self max
        float onHitWillTargetMaxFrac = 0.03f; // 3% of target max (steal)
    };

    class CombatLogic {
    public:
        // Main Logic Tick - Processes Regen, GCDs, and Combat State Timers
        static void Tick(float dt, const Config& cfg,
            ECS::StatsComponent& stats,
            ECS::CombatComponent& combat);

        // State Transitions
        static void EnterCombat(ECS::CombatComponent& combat);
        static void OnAttackCommand(ECS::CombatComponent& actor, bool viableTarget);

        // Combat Mechanics
        static void ProcessHit(const Config& cfg,
            ECS::StatsComponent& attackerStats, ECS::CombatComponent& attackerCombat,
            ECS::StatsComponent& defenderStats, ECS::CombatComponent& defenderCombat);

        static void ApplyDamage(const Config& cfg, float amount,
            ECS::StatsComponent& targetStats,
            ECS::CombatComponent& targetCombat);
    };

} // namespace RF::Combat