#include "include/RiftGameSim/AbilityHooks.hpp"
#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"

#include <algorithm>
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
        // Y-up Canonical: Yaw rotates in the XZ plane.
        // Forward (yaw=0) is +X, 90deg is +Z.
        const float c = std::cos(yaw);
        const float s = std::sin(yaw);
        return RF::Vec3{ c, 0.0f, s };
    }

    static RF::Vec3 DeriveForward_(const RF::Transform& t) noexcept
    {
        return ForwardFromYaw_(t.yaw);
    }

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
        const std::uint32_t u = std::uint32_t(h >> 40);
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
            return world.ToWorld(t.GetPosition());
            };

        H.get_actor_forward = [&](RF::EntityID e) -> RF::Vec3 {
            RF::Transform t{};
            if (!state.get_transform(e, t)) return RF::Vec3{ 1,0,0 };
            return DeriveForward_(t);
            };

        // -------- Spatial queries --------

        H.raycast = [&](RF::EntityID self, const RF::Vec3& fromW, const RF::Vec3& toW, std::uint32_t mask)
            -> RiftAbilities::RaycastHit
            {
                RF::World::RayDesc d{};
                d.fromW = fromW;
                d.toW = toW;
                d.ignore = self;
                d.mask = mask;

                RF::World::Hit hit{};
                // Corrected: Mapping to the updated Raycast method
                if (!world.Raycast(d, hit)) return {};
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
                RF::World   ::CapsuleSweepDesc d{};
                d.fromW = fromW;
                d.toW = toW;
                d.radius = radius;
                d.halfHeight = halfHeight;
                d.ignore = self;
                d.mask = mask;

                RF::World::Hit hit{};
                // Corrected: Properly calling the sweep method
                if (!world.CapsuleSweepWorld(d, hit)) return {};
                return ToSweepHit_EntityOnly(hit);
            };

        // -------- Broadphase Helpers (Stubs) --------

        H.query_radial = [&](RF::EntityID, const RF::Vec3&, float) -> std::vector<RiftAbilities::RadialHit> {
            return {};
            };

        H.query_cone = [&](RF::EntityID, float, float) -> std::vector<RF::EntityID> {
            return {};
            };

        // -------- Stats / Systems (Stubs) --------

        H.get_class_base = [&](RF::EntityID, const char*) -> float { return 1.0f; };
        H.get_boss_will = [&](RF::EntityID) -> int { return 0; };
        H.has_status = [&](RF::EntityID, std::uint32_t) -> bool { return false; };
        H.remove_status = [&](RF::EntityID, std::uint32_t) {};
        H.apply_status = [&](RF::EntityID, std::uint32_t, float, float) {};

        // -------- Damage & Combat (Stubs) --------

        H.make_damage = [&](const RiftAbilities::AbilityDef&, const RiftAbilities::VariantDef&, const RiftAbilities::ExecCtx&, bool, float)
            -> RF::DamageSpec { return RF::DamageSpec{}; };

        H.apply_damage = [&](RF::EntityID, RF::EntityID, RF::DamageSpec) {};

        H.spawn_projectile = [&](const RiftAbilities::ProjectileSpawn&) {};
        // -------- Weapon / Variant Resolution --------

        H.get_weapon_class = [&state](RF::EntityID caster) -> std::string {
            // 1. Access the inventory component from ECS
            auto* inv = state.ecs().get<RF::ECS::InventoryComponent>(caster);
            if (!inv) return "Implement"; // Default to unarmed/spell casting

            // 2. Identify what is currently in the Main Hand slot
            auto mainHandIid = inv->save.equipped.main_hand();
            if (mainHandIid == RF::Inventory::kInvalidItemInstance) return "Implement";

            // 3. Find the specific weapon instance in the player's bag
            const auto* weapon = inv->save.bag.find_weapon(mainHandIid);
            if (!weapon) return "Implement";

            // 4. Deterministic Mapping: Hash -> JSON Variant String
            // These hashes correspond to your StarterSeed.hpp and Ability JSONs
            static const std::uint32_t hBlade = RF::Fnv1a32("BladeWeapon");
            static const std::uint32_t hGun = RF::Fnv1a32("Firearm");
            static const std::uint32_t hBow = RF::Fnv1a32("Bow");

            if (weapon->weaponClass == hBlade) return "Melee";
            if (weapon->weaponClass == hGun)   return "Gun";
            if (weapon->weaponClass == hBow)   return "Bow";

            return "Implement";
            };
        // -------- Deterministic RNG --------

        H.roll_crit = [&](RF::EntityID caster, std::uint32_t abilityId, std::uint64_t tick, float critChance) -> bool
            {
                const float p = std::clamp(critChance, 0.0f, 1.0f);
                std::uint64_t seed = 0xcbf29ce484222325ULL;
                seed ^= std::uint64_t(caster.v) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
                seed ^= std::uint64_t(abilityId) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
                seed ^= std::uint64_t(tick) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);

                const float r = HashToUnitFloat01_(SplitMix64_(seed));
                return r < p;
            };

        H.crit_mul = []() -> float { return 1.5f; };
        H.push_fx = [&](RF::EntityID, const RF::AbilityFX&) {};

        return H;

    }


} // namespace RF::GameSim  