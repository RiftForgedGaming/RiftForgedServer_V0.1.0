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
        static inline uint64_t splitmix64(uint64_t x) noexcept
        {
            x += 0x9E3779B97F4A7C15ull;
            uint64_t z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return z ^ (z >> 31);
        }

        static inline float u01(uint64_t x) noexcept
        {
            // Map high bits to [0,1). 24-bit resolution is fine for crit rolls.
            const uint32_t hi = static_cast<uint32_t>(x >> 40);
            return static_cast<float>(hi) * (1.0f / 16777216.0f);
        }

        static inline float clamp01(float v) noexcept
        {
            return std::clamp(v, 0.0f, 1.0f);
        }

        static inline uint32_t eid_u32(RF::EntityID e) noexcept
        {
            // Strong type; explicitly use its 32-bit invariant payload.
            return e.v;
        }

        static inline float bundle_total(const RiftAbilities::DamageBundle& b) noexcept
        {
            // Your DamageBundle: physical, radiant, shock, nature, frost, voidd
            return
                (b.physical) +
                (b.radiant) +
                (b.shock) +
                (b.nature) +
                (b.frost) +
                (b.voidd);
        }

        static inline float base_damage_from_def(const AbilityDef& a) noexcept
        {
            // Primary: tuning.bundle * tuning.scalarVsBase * tuning.scalar_vs_class_base
            const float scalar_base = a.tuning.scalarVsBase;
            const float scalar_vs_class = a.tuning.scalar_vs_class_base;

            float dmg = bundle_total(a.tuning.bundle);
            dmg *= (scalar_base > 0.0f ? scalar_base : 1.0f);
            dmg *= (scalar_vs_class > 0.0f ? scalar_vs_class : 1.0f);

            return (dmg > 0.0f ? dmg : 0.0f);
        }

        static inline float crit_multiplier() noexcept
        {
            // AbilityDef doesn't define crit mult. Default.
            return 2.0f;
        }

    } // anonymous namespace

    AbilityGateResult AbilityGate::ApplyAbility(const AbilityDef& ability, const GateContext& context)
    {
        AbilityGateResult r{};

        if (!context.isValid) {
            r.errors.emplace_back("context invalid");
            return r;
        }

        if (!CanUseAbility(ability, context)) {
            r.errors.emplace_back("cannot use ability");
            return r;
        }

        // Crit is a roll unless caller forced it via context.isCrit.
        r.crit = context.isCrit ? true : RollCrit(ability, context);

        r.damage = ApplyDamage(ability, context);

        if (r.crit) {
            r.damage *= crit_multiplier();
        }

        // Interpret damageBonus as additive multiplier bonus.
        // Example: +0.20 => +20% damage. Clamp to prevent nonsense.
        const float bonus = std::clamp(context.damageBonus, -0.95f, 100.0f);
        r.damage *= (1.0f + bonus);

        if (r.damage < 0.0f) r.damage = 0.0f;

        // Report statuses applied (names only).
        r.appliedStatuses.reserve(ability.applies.size());
        for (const auto& s : ability.applies) {
            r.appliedStatuses.emplace_back(s.name);
        }

        // Side effects are stubs here; you don't have State/World in this interface.
        ApplyStatuses(ability, context);
        ApplySpecialEffects(ability, context);

        r.success = r.errors.empty();
        return r;
    }

    bool AbilityGate::RollCrit(const AbilityDef& ability, const GateContext& context)
    {
        // If your context has invalid EIDs, keep behavior deterministic and conservative.
        if (!context.caster.valid() || !context.target.valid()) {
            return false;
        }

        // crit_bonus is additive chance bonus. Clamp into [0,1].
        const float chance = clamp01(ability.crit_bonus);
        if (chance <= 0.0f) return false;

        // Deterministic per (caster,target,ability.id_hash).
        // Entity contribution is strictly 32-bit (EntityID.v).
        uint64_t seed = 0xA1B2C3D4E5F60789ull;

        seed ^= splitmix64(static_cast<uint64_t>(eid_u32(context.caster)));
        seed ^= splitmix64(static_cast<uint64_t>(eid_u32(context.target)) ^ 0x9E3779B97F4A7C15ull);
        seed ^= splitmix64(static_cast<uint64_t>(ability.id_hash) ^ 0xD1B54A32D192ED03ull);

        const float roll = u01(splitmix64(seed));
        return roll < chance;
    }

    float AbilityGate::ApplyDamage(const AbilityDef& ability, const GateContext& context)
    {
        (void)context;
        return base_damage_from_def(ability);
    }

    void AbilityGate::ApplyStatuses(const AbilityDef& ability, const GateContext& context)
    {
        (void)ability;
        (void)context;
        // Stub: real status application requires access to target state + status resolver tables.
    }

    bool AbilityGate::CanUseAbility(const AbilityDef& ability, const GateContext& context)
    {
        (void)ability;

        // Minimal gating: respect context validity.
        // If you later pass in cooldown/will state, gate here.
        return context.isValid;
    }

    void AbilityGate::ApplySpecialEffects(const AbilityDef& ability, const GateContext& context)
    {
        (void)ability;
        (void)context;
        // Stub: hook for native handlers and special ability logic (ability.native / ability.riftstep).
    }

} // namespace RiftAbilitiesGate
