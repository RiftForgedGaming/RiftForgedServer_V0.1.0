#pragma once

#include <functional>
#include <vector>
#include <string>
#include <optional>
#include <algorithm> // std::max

#include "include/RiftShared/Ids.hpp"    // RF::EntityID
#include "include/RiftShared/Math.hpp"   // RF::Vec3
#include "include/RiftShared/Combat.hpp" // Dmg_*, DamageSpec, AbilityFX, eid_u32

namespace RiftAbilities {

    using RF::EntityID;
    using RF::Vec3;
    using RF::DamageSpec;
    using RF::AbilityFX;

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

    // ---- Hooks surface ----
    struct Hooks {
        // Stats / resource queries
        std::function<float(EntityID, const char*)> get_class_base;   // class base scalar
        std::function<int(EntityID)>                get_boss_will;    // for Inevitable Null etc.

        // Status systems
        std::function<bool(EntityID, uint32_t)>               has_status;
        std::function<void(EntityID, uint32_t)>               remove_status;
        std::function<void(EntityID, uint32_t, float, float)> apply_status;

        // Damage application
        std::function<void(EntityID, EntityID, DamageSpec)>   apply_damage;

        // Spatial queries
        std::function<Vec3(EntityID)> get_actor_pos;          // world pos
        std::function<Vec3(EntityID)> get_actor_forward;      // forward dir

        std::function<std::vector<RadialHit>(
            EntityID, const Vec3&, float)>                    query_radial; // around point

        std::function<std::vector<EntityID>(
            EntityID, float, float)>                          query_cone;   // cone in front of caster

        std::function<RaycastHit(
            EntityID, const Vec3&, const Vec3&, uint32_t)>    raycast;      // hitscan

        // Crit / RNG
        std::function<bool(EntityID, uint32_t, uint64_t, float)> roll_crit;  // (caster, abilityId, tick, bonus)
        std::function<float()>                                   crit_mul;   // returns crit multiplier

        // FX
        std::function<void(EntityID, const AbilityFX&)>          push_fx;

        // Helper falloff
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
