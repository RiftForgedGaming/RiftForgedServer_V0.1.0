// File: include/RiftAbilitiesGate/Hooks.hpp

#pragma once

#include <functional>
#include <vector>
#include <string>
#include <optional>
#include <algorithm> // std::max

#include "include/RiftShared/Ids.hpp"    // RF::EntityID
#include "include/RiftShared/Math.hpp"   // RF::Vec3
#include "include/RiftShared/Combat.hpp" // Dmg_*, DamageSpec, AbilityFX, eid_u32
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
namespace RiftAbilities {

    using RF::EntityID;
    using RF::Vec3;
    using RF::DamageSpec;
    using RF::AbilityFX;
   
    struct ExecCtx {
        RF::EntityID caster;
        RF::EntityID target;
        RF::AbilityID abilityId;
        RF::Tick tick{};
        std::optional<Vec3> aimDir;
        std::string weaponClass;
    };

    // ---- query types ----

    struct RadialHit {
        EntityID eid{};
        float    dist{ 0.0f };
    };

    struct RaycastHit {
        bool     hit{ false };
        EntityID hitEid{};
        Vec3     hitPoint{};
    };
    
    struct CapsuleSweepHit {
        bool     hit{ false };
        EntityID hitEid{};
        float    fraction{ 1.0f };
        Vec3     hitPoint{};
        Vec3     hitNormal{};
    };

    struct ProjectileSpawn {
        // Deterministic spawn request emitted by runtime
        EntityID    caster{};
        AbilityID   abilityId{};
        std::string weaponClass;      // keep for debugging; can be removed later

        Vec3        posW{};
        Vec3        velW{};
        Vec3        gravityW{ 0,0,-9.81f };

        float       lifeS{ 3.0f };    // typically range/speed
        float       radiusM{ 0.02f }; // optional; for now arrows can still be ray segments
        std::uint32_t mask{ 0 };

        int         pierceCount{ 0 };
        float       pierceScale{ 1.0f };

        bool        sticky{ false };  // if true: stop on terrain hit and create locus later
    };
 
    // ---- Hooks surface ----
    struct Hooks {
        std::function<float(EntityID, const char*)> get_class_base;
        std::function<int(EntityID)>                get_boss_will;

        std::function<bool(EntityID, uint32_t)>               has_status;
        std::function<void(EntityID, uint32_t)>               remove_status;
        std::function<void(EntityID, uint32_t, float, float)> apply_status;

        std::function<void(EntityID, EntityID, DamageSpec)>   apply_damage;

        std::function<Vec3(EntityID)> get_actor_pos;
        std::function<Vec3(EntityID)> get_actor_forward;

        std::function<CapsuleSweepHit(
            EntityID self,
            const Vec3& fromW,
            const Vec3& toW,
            float radius,
            float halfHeight,
            std::uint32_t mask
        )> capsule_sweep;

        std::function<std::vector<RadialHit>(EntityID, const Vec3&, float)> query_radial;
        std::function<std::vector<EntityID>(EntityID, float, float)>        query_cone;

        std::function<RaycastHit(EntityID, const Vec3&, const Vec3&, uint32_t)> raycast;

        std::function<void(const ProjectileSpawn&)> spawn_projectile;

            std::function<void(EntityID, const RF::Transform&)> set_entity_transform;
        // NOW PARSES because AbilityDef is known from AbilityDef.hpp include above
        std::function<DamageSpec(
            const AbilityDef& A,
            const VariantDef& V,
            const ExecCtx& ctx,
            bool isCrit,
            float critMul
        )> make_damage;

        std::function<bool(EntityID, uint32_t, uint64_t, float)> roll_crit;
        std::function<float()>                                   crit_mul;

        std::function<void(EntityID, const AbilityFX&)>          push_fx;

        static float LinearFalloff(float dist, float radius, float minPct) {
            if (radius <= 0.0f) return 1.0f;
            const float t = dist / radius;
            if (t >= 1.0f)  return 0.0f;
            const float raw = 1.0f - t;
            return std::max(minPct, raw);
        }
    };

    // ---- small math helpers used by runtime ----

    inline Vec3 v_add(const Vec3& a, const Vec3& b) {
        return Vec3{ a.x + b.x, a.y + b.y, a.z + b.z };
    }

    inline Vec3 v_mul(const Vec3& a, float s) {
        return Vec3{ a.x * s, a.y * s, a.z * s };
    }

    inline Vec3 make_ray_to(const Vec3& origin, const Vec3& dir, float range) {
        return v_add(origin, v_mul(dir, range));
    }

    inline Vec3 actor_pos_or_zero(const Hooks& H, EntityID e) {
        return H.get_actor_pos ? H.get_actor_pos(e) : Vec3{ 0,0,0 };
    }

    inline Vec3 actor_forward_or_default(const Hooks& H, EntityID e) {
        return H.get_actor_forward ? H.get_actor_forward(e) : Vec3{ 1,0,0 };
    }

    inline bool roll_crit_or_false(const Hooks& H,
        EntityID caster,
        uint32_t abilityId,
        uint64_t tick,
        float critBonus)
    {
        if (!H.roll_crit) return false;
        return H.roll_crit(caster, abilityId, tick, critBonus);
    }

    inline float crit_mul_or_default(const Hooks& H) {
        if (!H.crit_mul) return 1.0f;
        return H.crit_mul();
    }

} // namespace RiftAbilities
