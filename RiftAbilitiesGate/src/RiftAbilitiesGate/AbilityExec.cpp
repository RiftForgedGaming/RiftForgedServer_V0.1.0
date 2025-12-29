#include "pch.h"
#include "include/RiftAbilitiesGate/AbilityExec.hpp"

#include <algorithm>

namespace RiftAbilitiesRuntime {

    // Works for both strong-typedef IDs (with .v) and plain integer IDs.
    template <class T>
    static inline std::uint32_t u32_id(const T& x) noexcept {
        if constexpr (requires { x.v; }) return static_cast<std::uint32_t>(x.v);
        else return static_cast<std::uint32_t>(x);
    }

    template <class T>
    static inline std::uint64_t u64_tick(const T& x) noexcept {
        if constexpr (requires { x.v; }) return static_cast<std::uint64_t>(x.v);
        else return static_cast<std::uint64_t>(x);
    }

    const Variant* PickVariant(const Ability& A, std::string_view weaponClass) noexcept
    {
        if (!weaponClass.empty()) {
            auto it = A.variants.find(std::string(weaponClass));
            if (it != A.variants.end()) return &it->second;
        }
        auto itAll = A.variants.find("All");
        if (itAll != A.variants.end()) return &itAll->second;

        auto itDef = A.variants.find("Default");
        if (itDef != A.variants.end()) return &itDef->second;

        if (!A.variants.empty()) return &A.variants.begin()->second;
        return nullptr;
    }

    static RF::DamageSpec BuildDamage(
        const Ability& A,
        const Variant& V,
        const ExecCtx& ctx,
        const Hooks& H,
        bool isCrit,
        float critMul)
    {
        if (H.make_damage) return H.make_damage(A, V, ctx, isCrit, critMul);
        return RF::DamageSpec{};
    }

    static RF::Vec3 ChooseDir(const ExecCtx& ctx, const Hooks& H)
    {
        if (ctx.aimDir.has_value()) return *ctx.aimDir;
        return RiftAbilities::actor_forward_or_default(H, ctx.caster);
    }
    bool Execute(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR, const NativeRegistry& NR) {
        // 1. Check for Native Handler (Special Logic like Riftstep)
        if (A.native.enabled && !A.native.handler_name.empty()) {
            if (auto fn = NR.find(A.native.handler_name)) {
                return fn(A, ctx, H, SR); // Jumps to specialized code
            }
        }

        // 2. Fallback to Data-Driven (Standard Logic like Basic Attack)
        return ExecuteDataDriven(A, ctx, H, SR, nullptr);
    }

    bool ExecuteDataDriven(
        const Ability& A,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver&,
        ExecTrace* trace)
    {
        const Variant* V = PickVariant(A, ctx.weaponClass);
        if (!V) return false;

        // Deterministic crit: uses ctx.tick
        const bool isCrit = RiftAbilities::roll_crit_or_false(
            H,
            ctx.caster,
            u32_id(ctx.abilityId),
            u64_tick(ctx.tick),
            A.crit_bonus
        );
        const float critMul = isCrit ? RiftAbilities::crit_mul_or_default(H) : 1.0f;

        const RF::Vec3 originW = RiftAbilities::actor_pos_or_zero(H, ctx.caster);
        const RF::Vec3 dirW = ChooseDir(ctx, H);

        switch (V->kind) {

        case RiftAbilities::DeliveryKind::RayBox:
        {
            if (!H.raycast || !H.apply_damage) return false;

            const float range = (V->range_m > 0.0f) ? V->range_m : 3.0f;
            const RF::Vec3 toW = RiftAbilities::make_ray_to(originW, dirW, range);

            if (trace) trace->raycasts++;
            const auto rh = H.raycast(ctx.caster, originW, toW, 0u);
            if (!rh.hit) return false;

            const RF::DamageSpec dmg = BuildDamage(A, *V, ctx, H, isCrit, critMul);

            if (trace) trace->damage_calls++;
            H.apply_damage(ctx.caster, rh.hitEid, dmg);
            return true;
        }

        case RiftAbilities::DeliveryKind::MeleeHit:
        {
            if (!H.capsule_sweep || !H.apply_damage) return false;

            const float range = (V->range_m > 0.0f) ? V->range_m : 2.5f;
            const float radius = (V->radius_m > 0.0f) ? V->radius_m : 0.35f;
            const float halfHeight = 0.75f;
            const std::uint32_t mask = 0u;

            const RF::Vec3 toW = RiftAbilities::make_ray_to(originW, dirW, range);

            if (trace) trace->sweeps++;
            const auto sh = H.capsule_sweep(ctx.caster, originW, toW, radius, halfHeight, mask);
            if (!sh.hit) return false;

            const RF::DamageSpec dmg = BuildDamage(A, *V, ctx, H, isCrit, critMul);

            if (trace) trace->damage_calls++;
            H.apply_damage(ctx.caster, sh.hitEid, dmg);
            return true;
        }

        case RiftAbilities::DeliveryKind::Projectile:
        {
            if (!H.spawn_projectile) return false;

            const float speed = (V->speed_ms > 0.0f) ? V->speed_ms : 30.0f;
            const float range = (V->range_m > 0.0f) ? V->range_m : 30.0f;

            RiftAbilities::ProjectileSpawn sp{};
            sp.caster = ctx.caster;
            sp.abilityId = ctx.abilityId;
            sp.weaponClass = ctx.weaponClass;

            sp.posW = originW;
            sp.velW = RF::Vec3{ dirW.x * speed, dirW.y * speed, dirW.z * speed };
            sp.gravityW = RF::Vec3{ 0,0,-9.81f };

            sp.lifeS = (speed > 1e-6f) ? (range / speed) : 3.0f;
            sp.mask = 0u;
            sp.pierceCount = V->pierce_count;
            sp.pierceScale = V->pierce_scale;
            sp.sticky = V->sticky;

            H.spawn_projectile(sp);
            if (trace) trace->projectiles_spawned++;
            return true;
        }

        default:
            return false;
        }
    }

} // namespace RiftAbilitiesRuntime
