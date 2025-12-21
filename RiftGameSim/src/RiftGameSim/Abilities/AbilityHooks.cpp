// RiftGameSim/src/RiftGameSim/Abilities/AbilityHooks.cpp

#include "include/RiftGameSim/AbilityHooks.hpp"

#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"

#include <algorithm> // clamp
#include <cmath>
#include <cstdint>
#include <vector>

namespace RF::GameSim {

    // ------------------------ Local helpers ------------------------

    static RiftAbilities::RaycastHit ToRayHit_EntityOnly(const RF::World::Hit& h) noexcept
    {
        RiftAbilities::RaycastHit out{};
        if (h.kind != RF::World::HitKind::Entity) return out;
        if (h.entity.v == 0 || h.entity.v == RF::kInvalidEID.v) return out;

        out.hit = true;
        out.hitEid = h.entity;
        out.hitPoint = h.pointW;
        return out;
    }

    static RiftAbilities::CapsuleSweepHit ToSweepHit_EntityOnly(const RF::World::Hit& h) noexcept
    {
        RiftAbilities::CapsuleSweepHit out{};
        if (h.kind != RF::World::HitKind::Entity) return out;
        if (h.entity.v == 0 || h.entity.v == RF::kInvalidEID.v) return out;

        out.hit = true;
        out.hitEid = h.entity;
        out.fraction = h.fraction;
        out.hitPoint = h.pointW;
        out.hitNormal = h.normalW;
        return out;
    }

    static RF::Vec3 ForwardFromYaw_(float yaw) noexcept
    {
        // Z-up, yaw rotates in XY plane
        const float c = std::cos(yaw);
        const float s = std::sin(yaw);
        return RF::Vec3{ c, s, 0.0f };
    }

    // If RF::Transform has a yaw member, we’ll use it; otherwise default forward.
    template <class T>
    concept HasYawMember = requires(const T & t) { t.yaw; };

    static RF::Vec3 DeriveForward_(const RF::Transform& t) noexcept
    {
        if constexpr (HasYawMember<RF::Transform>) {
            return ForwardFromYaw_(t.yaw);
        }
        else {
            return RF::Vec3{ 1,0,0 };
        }
    }

    // SplitMix64 for deterministic pseudo-randomness (stable, fast).
    static std::uint64_t SplitMix64_(std::uint64_t x) noexcept
    {
        x += 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        x = x ^ (x >> 31);
        return x;
    }

    static float HashToUnitFloat01_(std::uint64_t h) noexcept
    {
        // Take 24 high-ish bits -> [0,1)
        const std::uint32_t u = std::uint32_t(h >> 40); // 24 bits
        return float(u) * (1.0f / float(1u << 24));
    }

    // ------------------------ Public builder ------------------------

    RiftAbilities::Hooks BuildAbilityHooks(RF::RiftState& state, RF::World::RiftWorld& world)
    {
        RiftAbilities::Hooks H{};

        // -------- Pose / direction --------

        H.get_actor_pos = [&](RF::EntityID e) -> RF::Vec3 {
            RF::Transform t{};
            if (!state.get_transform(e, t)) return RF::Vec3{ 0,0,0 };

            // Assumption: RiftState transform is physics-local (P-space). Convert to world-space.
            const RF::Vec3 pP{ t.px, t.py, t.pz };
            return RF::VAdd(pP, world.originW());
            };

        H.get_actor_forward = [&](RF::EntityID e) -> RF::Vec3 {
            RF::Transform t{};
            if (!state.get_transform(e, t)) return RF::Vec3{ 1,0,0 };
            return DeriveForward_(t);
            };

        // -------- Spatial queries (RiftWorld = query truth) --------

        H.raycast = [&](RF::EntityID self, const RF::Vec3& fromW, const RF::Vec3& toW, std::uint32_t mask)
            -> RiftAbilities::RaycastHit
            {
                RF::World::RayDesc d{};
                d.fromW = fromW;
                d.toW = toW;
                d.ignore = self;
                d.mask = mask; // currently RiftWorld ignores mask; kept for API stability

                RF::World::Hit hit{};
                if (!world.RaycastWorld(d, hit)) return {};
                return ToRayHit_EntityOnly(hit);
            };

        H.capsule_sweep = [&](RF::EntityID self,
            const RF::Vec3& fromW,
            const RF::Vec3& toW,
            float radius,
            float halfHeight,
            std::uint32_t mask)
            -> RiftAbilities::CapsuleSweepHit
            {
                RF::World::CapsuleSweepDesc d{};
                d.fromW = fromW;
                d.toW = toW;
                d.radius = radius;
                d.halfHeight = halfHeight;
                d.ignore = self;
                d.mask = mask; // currently RiftWorld ignores mask; kept for API stability

                RF::World::Hit hit{};
                if (!world.CapsuleSweepWorld(d, hit)) return {};
                return ToSweepHit_EntityOnly(hit);
            };

        // These don’t exist in RiftWorld yet; return empty until you add broadphase helpers.
        H.query_radial = [&](RF::EntityID /*self*/, const RF::Vec3& /*centerW*/, float /*radiusM*/)
            -> std::vector<RiftAbilities::RadialHit>
            {
                return {};
            };

        H.query_cone = [&](RF::EntityID /*self*/, float /*rangeM*/, float /*arcDeg*/)
            -> std::vector<RF::EntityID>
            {
                return {};
            };

        // -------- Stats / resources (stubbed) --------

        H.get_class_base = [&](RF::EntityID /*e*/, const char* /*cls*/) -> float {
            // Wire this to your progression/stat tables later.
            return 1.0f;
            };

        H.get_boss_will = [&](RF::EntityID /*e*/) -> int {
            // Wire this to your boss component later.
            return 0;
            };

        // -------- Status systems (stubbed) --------

        H.has_status = [&](RF::EntityID /*e*/, std::uint32_t /*sid*/) -> bool {
            return false;
            };

        H.remove_status = [&](RF::EntityID /*e*/, std::uint32_t /*sid*/) {
            };

        H.apply_status = [&](RF::EntityID /*e*/, std::uint32_t /*sid*/, float /*durationS*/, float /*magOrStacks*/) {
            };

        // -------- Damage (stubbed) --------

        H.make_damage = [&](const RiftAbilities::AbilityDef& /*A*/,
            const RiftAbilities::VariantDef& /*V*/,
            const RiftAbilities::ExecCtx& /*ctx*/,
            bool /*isCrit*/,
            float /*critMul*/)
            -> RF::DamageSpec
            {
                // Host should build real DamageSpec from A.tuning.bundle + scalars + resist rules.
                return RF::DamageSpec{};
            };

        H.apply_damage = [&](RF::EntityID /*src*/, RF::EntityID /*dst*/, RF::DamageSpec /*spec*/) {
            // Wire to RiftCombat / RiftState component mutation later.
            };

        // -------- Projectile spawns (stubbed) --------

        H.spawn_projectile = [&](const RiftAbilities::ProjectileSpawn& /*sp*/) {
            // Wire to your projectile manager owned by RiftGameSim.
            // (Projectile sim should tick deterministically and use world.RaycastWorld per segment.)
            };

        // -------- Crit / RNG (deterministic) --------

        H.roll_crit = [&](RF::EntityID caster, std::uint32_t abilityId, std::uint64_t tick, float critChance)
            -> bool
            {
                const float p = std::clamp(critChance, 0.0f, 1.0f);

                // Stable seed: caster + ability + tick
                std::uint64_t seed = 0xcbf29ce484222325ULL;
                seed ^= std::uint64_t(caster.v) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
                seed ^= std::uint64_t(abilityId) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
                seed ^= std::uint64_t(tick) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);

                const float r = HashToUnitFloat01_(SplitMix64_(seed));
                return r < p;
            };

        H.crit_mul = [&]() -> float {
            // Keep it simple until you add a stat-driven crit multiplier.
            return 1.5f;
            };

        // -------- FX (stubbed) --------

        H.push_fx = [&](RF::EntityID /*e*/, const RF::AbilityFX& /*fx*/) {
            // Wire to your FX event emission later.
            };

        return H;
    }

} // namespace RF::GameSim
