// File: src/RiftAbilitiesGate/RiftAbilitiesGate.cpp
#include "include/RiftAbilitiesGate/RiftAbilitiesGate.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using AbilityDef = RiftAbilities::AbilityDef;

namespace RiftAbilitiesGate {

    namespace {
        // Deterministic SplitMix64 (fast, stable, no global state).
        static inline uint64_t splitmix64(uint64_t x) noexcept {
            x += 0x9E3779B97F4A7C15ull;
            uint64_t z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return z ^ (z >> 31);
        }

        static inline float u01(uint64_t x) noexcept {
            const uint32_t hi = static_cast<uint32_t>(x >> 40);
            return static_cast<float>(hi) * (1.0f / 16777216.0f);
        }

        static inline float clamp01(float v) noexcept {
            return std::clamp(v, 0.0f, 1.0f);
        }

        static inline uint32_t eid_u32(RF::EntityID e) noexcept {
            return e.v;
        }

        static inline float bundle_total(const RiftAbilities::DamageBundle& b) noexcept {
            return (b.physical) + (b.radiant) + (b.shock) +
                (b.nature) + (b.frost) + (b.voidd);
        }

        static inline float base_damage_from_def(const AbilityDef& a) noexcept {
            const float scalar_base = a.tuning.scalarVsBase;
            const float scalar_vs_class = a.tuning.scalar_vs_class_base;
            float dmg = bundle_total(a.tuning.bundle);
            dmg *= (scalar_base > 0.0f ? scalar_base : 1.0f);
            dmg *= (scalar_vs_class > 0.0f ? scalar_vs_class : 1.0f);
            return (dmg > 0.0f ? dmg : 0.0f);
        }
    }

    AbilityGateResult AbilityGate::ApplyAbility(const AbilityDef& ability, const GateContext& context) {
        AbilityGateResult r{};

        if (!context.isValid) {
            r.errors.emplace_back("context invalid");
            return r;
        }

        if (!CanUseAbility(ability, context)) {
            r.errors.emplace_back("cannot use ability");
            return r;
        }

        // 1. Resolve Critical Hit
        // If context.isCrit is true, it's an automatic success (used for test validation).
        r.crit = context.isCrit ? true : RollCrit(ability, context);

        // 2. Resolve Damage
        r.damage = ApplyDamage(ability, context);

        // Apply a standard 2.0x multiplier for crits (Can be moved to Tuning later)
        if (r.crit) {
            r.damage *= 2.0f;
        }

        // 3. Apply Multipliers (Buffs/Debuffs)
        const float bonus = std::clamp(context.damageBonus, -0.95f, 100.0f);
        r.damage *= (1.0f + bonus);

        if (r.damage < 0.0f) r.damage = 0.0f;

        r.appliedStatuses.reserve(ability.applies.size());
        for (const auto& s : ability.applies) {
            r.appliedStatuses.emplace_back(s.name);
        }

        r.success = r.errors.empty();
        return r;
    }

    bool AbilityGate::RollCrit(const AbilityDef& ability, const GateContext& context) {
        if (!context.caster.valid() || !context.target.valid()) {
            return false;
        }

        // Architecture: Total Chance = Caster's Base Stats + Ability's Bonus
        // Example: 0.05 (5% from Dex) + 0.10 (10% from Sword Skill) = 15%
        const float totalChance = clamp01(context.casterCritBase + ability.crit_bonus);

        if (totalChance <= 0.00001f) return false;
        if (totalChance >= 0.99999f) return true;

        // SEEDING STRATEGY:
        // We want the same caster hitting the same target with the same ability 
        // to have a predictable but "random" outcome.
        uint64_t seed = 0xA1B2C3D4E5F60789ull;

        // Mix in Caster ID
        seed ^= splitmix64(static_cast<uint64_t>(eid_u32(context.caster)));
        // Mix in Target ID (with bit flip to distinguish from caster)
        seed ^= splitmix64(static_cast<uint64_t>(eid_u32(context.target)) ^ 0x5555555555555555ull);
        // Mix in Ability ID
        seed ^= splitmix64(static_cast<uint64_t>(ability.id_hash) ^ 0xAAAAAAAAAAAAAAAAull);

        // Perform the roll
        const float roll = u01(splitmix64(seed));

        return roll < totalChance;
    }

    float AbilityGate::ApplyDamage(const AbilityDef& ability, const GateContext& context) {
        (void)context;
        return base_damage_from_def(ability);
    }

    bool AbilityGate::CanUseAbility(const AbilityDef& ability, const GateContext& context) {
        (void)ability;
        return context.isValid;
    }

    void AbilityGate::ApplyStatuses(const AbilityDef& ability, const GateContext& context) {
        (void)ability; (void)context;
    }

    void AbilityGate::ApplySpecialEffects(const AbilityDef& ability, const GateContext& context) {
        (void)ability; (void)context;
    }

} // namespace RiftAbilitiesGate