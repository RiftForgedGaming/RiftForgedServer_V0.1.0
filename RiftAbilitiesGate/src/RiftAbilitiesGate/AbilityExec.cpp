#include "pch.h"
#include "include/RiftAbilitiesGate/AbilityExec.hpp"

#include <algorithm>

namespace RiftAbilitiesRuntime {

    // --- Native Handler Implementations ---

    static bool Native_BasicAttack(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR) {
        // Basic attacks typically follow the standard data-driven flow (Sweeps/Projectiles)
        return ExecuteDataDriven(A, ctx, H, SR, nullptr);
    }
    static RF::Vec3 ChooseDir(const ExecCtx& ctx, const Hooks& H) {
        if (ctx.aimDir.has_value()) return *ctx.aimDir;
        return RiftAbilities::actor_forward_or_default(H, ctx.caster);
    }

    static bool Native_Riftstep(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR) {
        if (!H.get_actor_pos || !H.capsule_sweep || !H.set_entity_transform) return false;

        const auto& params = A.riftstep.value_or(RiftAbilities::RiftstepParams{});
        const RF::Vec3 originW = H.get_actor_pos(ctx.caster);
        const RF::Vec3 dirW = ChooseDir(ctx, H);

        // ARCHITECTURE: Sweep at center-mass (pivot + half-height) 
        // to avoid clipping the terrain heightfield or floor collider.
        const float centerHeight = 0.75f;
        RF::Vec3 sweepStart = originW; sweepStart.y += centerHeight;
        RF::Vec3 targetW = originW + (dirW * params.max_range_m);
        RF::Vec3 sweepEnd = targetW; sweepEnd.y += centerHeight;

        // Radius and Half-Height must match the character's actual physical capsule
        auto hit = H.capsule_sweep(ctx.caster, sweepStart, sweepEnd, params.radius_m, centerHeight, 0);

        // If we hit geometry, use the hit point, else use the max range
        RF::Vec3 finalPos = hit.hit ? hit.hitPoint : targetW;

        // Reset Y to the ground plane (original originW.y)
        finalPos.y = originW.y;

        // Back off if we hit a wall to prevent getting stuck inside the margin
        if (hit.hit) {
            finalPos = finalPos - (dirW * 0.1f);
        }

        RF::Transform tf;
        tf.px = finalPos.x; tf.py = finalPos.y; tf.pz = finalPos.z;
        tf.yaw = std::atan2(dirW.x, dirW.z); // Maintain look direction

        H.set_entity_transform(ctx.caster, tf);
        return true;
    }

    // --- Registration ---

    void RegisterAllNativeHandlers(NativeRegistry& reg) {
        reg.register_handler("BasicAttack", &Native_BasicAttack);
        reg.register_handler("Riftstep", &Native_Riftstep);
    }

    // --- Helpers ---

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

    const Variant* PickVariant(const Ability& A, std::string_view weaponClass) noexcept {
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

    static RF::DamageSpec BuildDamage(const Ability& A, const Variant& V, const ExecCtx& ctx, const Hooks& H, bool isCrit, float critMul) {
        if (H.make_damage) return H.make_damage(A, V, ctx, isCrit, critMul);
        return RF::DamageSpec{};
    }

    static float ResolveConsumption(const Ability& A, RF::EntityID target, const Hooks& H, const StatusResolver& SR) {
        // Check if ability has any synergies and we have the necessary hooks
        if (A.tuning.consume_muls.empty() || !H.has_status || !H.remove_status) return 1.0f;

        float totalMul = 1.0f;
        for (const auto& [statusName, multiplier] : A.tuning.consume_muls) {
            // 1. Convert String Name -> uint32_t ID using the Resolver
            auto statusInfo = SR(statusName);
            if (!statusInfo) continue; // Unknown status name in JSON

            uint32_t statusId = statusInfo->id;

            // 2. Query hooks using the numeric ID
            if (H.has_status(target, statusId)) {
                // 3. Perform atomic consumption
                H.remove_status(target, statusId);
                totalMul *= multiplier;
            }
        }
        return totalMul;
    }

    // --- Execution Entrypoints ---

    bool Execute(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR, const NativeRegistry& NR) {
        if (A.native.enabled && !A.native.handler_name.empty()) {
            if (auto fn = NR.find(A.native.handler_name)) {
                return fn(A, ctx, H, SR);
            }
        }
        return ExecuteDataDriven(A, ctx, H, SR, nullptr);
    }

    bool ExecuteDataDriven(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR, ExecTrace* trace) {
        const Variant* V = PickVariant(A, ctx.weaponClass);
        if (!V) return false;

        const bool isCrit = RiftAbilities::roll_crit_or_false(H, ctx.caster, u32_id(ctx.abilityId), u64_tick(ctx.tick), A.crit_bonus);
        const float critMul = isCrit ? RiftAbilities::crit_mul_or_default(H) : 1.0f;

        const RF::Vec3 originW = RiftAbilities::actor_pos_or_zero(H, ctx.caster);
        const RF::Vec3 dirW = ChooseDir(ctx, H);

        switch (V->kind) {
   case RiftAbilities::DeliveryKind::RayBox: {
            if (!H.raycast || !H.apply_damage) return false;
            const float range = (V->range_m > 0.0f) ? V->range_m : 3.0f;

            // 1. ARCHITECTURE: Lift to Center-Mass (Y + 0.75m)
            // A RayBox fired from the feet (originW) clips the floor immediately.
            // We lift it to chest height to ensure a clean line of sight.
            RF::Vec3 rayStart = originW; 
            rayStart.y += 0.75f;

            // 2. DETERMINISTIC FIX: Escape Offset
            // Move start point 0.1m forward to prevent hitting the caster's own collider.
            const float escape = 0.1f;
            rayStart = rayStart + (dirW * escape);

            // Calculate end point
            const RF::Vec3 toW = RiftAbilities::make_ray_to(rayStart, dirW, range);

            if (trace) trace->raycasts++;
            
            // 3. Execute the Raycast (passing 0 as mask for now, or caster ID if raycast hook supports exclusion)
            // Note: Your raycast hook signature currently takes a uint32 mask. 
            // Ideally, it should take an 'ignore' EID like capsule_sweep does.
            // For this test to pass with the current hook, the 'escape' offset is critical.
            const auto rh = H.raycast(ctx.caster, rayStart, toW, 0u);
            
            if (!rh.hit) return false;

            // 4. Synergy & Resolution
            float synergyMul = ResolveConsumption(A, rh.hitEid, H, SR);
            RF::DamageSpec dmg = BuildDamage(A, *V, ctx, H, isCrit, critMul * synergyMul);

            if (trace) trace->damage_calls++;
            H.apply_damage(ctx.caster, rh.hitEid, dmg);
            return true;
        }
        case RiftAbilities::DeliveryKind::MeleeHit: {
            if (!H.capsule_sweep || !H.apply_damage) return false;

            const float range = (V->range_m > 0.0f) ? V->range_m : 2.5f;
            const float radius = (V->radius_m > 0.0f) ? V->radius_m : 0.35f;
            const float halfHeight = 0.75f;

            // ARCHITECTURE: Start at center-mass (0.75m up)
            RF::Vec3 sweepStart = originW;
            sweepStart.y += 0.75f;

            // DETERMINISTIC FIX: Larger Escape Offset (0.15m)
            // Ensure we are definitely outside the caster's collision margin.
            const float escape = 0.15f;
            RF::Vec3 escapedStart = sweepStart + (dirW * escape);

            // Sweep slightly beyond the intended range to account for floating point epsilon
            RF::Vec3 sweepEnd = sweepStart + (dirW * (range + 0.1f));

            if (trace) trace->sweeps++;

            // Perform query passing caster as the 'ignore' entity
            const auto sh = H.capsule_sweep(ctx.caster, escapedStart, sweepEnd, radius, halfHeight, 0u);

            if (!sh.hit) return false;

            // Hit confirmed -> Resolve Synergy
            float synergyMul = ResolveConsumption(A, sh.hitEid, H, SR);
            RF::DamageSpec dmg = BuildDamage(A, *V, ctx, H, isCrit, critMul * synergyMul);

            if (trace) trace->damage_calls++;
            H.apply_damage(ctx.caster, sh.hitEid, dmg);
            return true;
        }
        case RiftAbilities::DeliveryKind::Projectile: {
            if (!H.spawn_projectile) return false;
            const float speed = (V->speed_ms > 0.0f) ? V->speed_ms : 30.0f;
            const float range = (V->range_m > 0.0f) ? V->range_m : 30.0f;

            RiftAbilities::ProjectileSpawn sp{};
            sp.caster = ctx.caster;
            sp.abilityId = ctx.abilityId;
            sp.weaponClass = ctx.weaponClass;
            sp.posW = originW;
            sp.velW = RF::Vec3{ dirW.x * speed, dirW.y * speed, dirW.z * speed };
            sp.gravityW = RF::Vec3{ 0, -9.81f, 0 }; // Consistent gravity axis
            sp.lifeS = (speed > 1e-6f) ? (range / speed) : 3.0f;

            // NOTE: Consumption for projectiles happens in the Projectile Manager, 
            // not at spawn time, because the target isn't known yet.

            H.spawn_projectile(sp);
            if (trace) trace->projectiles_spawned++;
            return true;
        }
        case RiftAbilities::DeliveryKind::Radial: {
            if (!H.query_radial || !H.apply_damage) return false;
            const float radius = (V->radius_m > 0.0f) ? V->radius_m : 3.0f;

            // Query all targets in range
            auto hits = H.query_radial(ctx.caster, originW, radius);
            if (hits.empty()) return false;

            for (const auto& hit : hits) {
                // DETERMINISTIC: Resolve consumption for every individual hit target
                float synergyMul = ResolveConsumption(A, hit.eid, H, SR);

                // Calculate falloff (if any) using the distance provided by the query
                float falloff = Hooks::LinearFalloff(hit.dist, radius, A.aoe.falloff_min_pct);

                RF::DamageSpec dmg = BuildDamage(A, *V, ctx, H, isCrit, critMul * synergyMul * falloff);
                H.apply_damage(ctx.caster, hit.eid, dmg);
            }
            return true;
        }
        default: return false;
        }
    }

} // namespace RiftAbilitiesRuntime