#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <unordered_map>
#include <optional>
#include <cmath>

//
// RiftAbilitiesHooks.hpp — minimal, dependency-free hook surface
// This header defines the types and function hooks the abilities runtime
// will call into. You provide implementations on the game/server side.
//
// Notes:
// - All hooks are OPTIONAL. If a hook is unset, the ability executor will
//   no-op that feature (e.g., no status apply, no radial query, etc.).
// - Vec3 here is a local POD (float x,y,z). Adapt to your engine as needed.
// - Damage school flags are bitmasks; keep in sync with your combat layer.
// - Boss/environment hooks are present but optional. If unused, leave null.
//
// Suggested include path: include/RiftAbilities/RiftAbilitiesHooks.hpp
//

namespace RiftAbilities {

    // --------- trivial PODs (no external deps) ---------

    struct Vec3 {
        float x{ 0 }, y{ 0 }, z{ 0 };
    };

    using EntityID = uint64_t;       // adapt if you use a different type
    using AbilityId = uint32_t;      // FNV1a32 of "id_path" is recommended
    using StatusId = uint32_t;      // comes from your (statusName -> id) table

    // Damage school flags (bitmask). Keep these aligned with your combat resolver.
    enum : uint32_t {
        Dmg_Physical = 1u << 0,
        Dmg_Radiant = 1u << 1,
        Dmg_Shock = 1u << 2,
        Dmg_Nature = 1u << 3,
        Dmg_Frost = 1u << 4,
        Dmg_Void = 1u << 5
    };

    // Weapon class (for variant selection)
    enum class WeaponClass : uint8_t { Melee, Gun, Bow, Implement };

    // ------------- delivery/query helpers -------------

    // Single target “radial query” hit record
    struct RadialHit {
        EntityID eid{ 0 };
        float    dist{ 0.f };   // distance from center
        Vec3     pos{};       // impact/feet position if you have it (optional)
    };

    // Result of a raycast/hitscan
    struct ProjectileImpact {
        bool     hit{ false };
        EntityID hitEid{ 0 };
        Vec3     hitPoint{};
    };

    // Minimal FX envelope (optional)
    struct AbilityFX {
        Vec3        origin{};
        Vec3        impact{};
        std::string vfx_id;   // free-form name ('fx_sunlance', etc.)
    };

    // ------------- combat payload types -------------

    struct DamageSpec {
        uint32_t    flags = Dmg_Physical; // bitmask of schools
        float       amount = 0.f;         // final flat amount in that school cluster
        std::string source_tag;           // e.g., "Sunlance", "Rimeburst"
    };

    // Optional DoT payload if you expose a DoT pipe (not required by runtime)
    struct DotSpec {
        uint32_t    flags = Dmg_Radiant;
        float       dps = 0.f;
        float       duration_s = 0.f;
        std::string source_tag;
    };

    // Status application helper: duration + opaque 'data' float.
    // You can reinterpret 'data' per status (e.g., taken multipliers, slow %, etc.)
    struct StatusApply {
        StatusId id{ 0 };
        float    duration_s{ 0 };
        float    data{ 0 }; // semantic depends on status; 0 if not used
    };

    // --------- environment strip handle (boss hazards) ---------

    struct EnvStripHandle {
        uint64_t id{ 0 }; // engine-defined handle/instance id
        explicit operator bool() const { return id != 0; }
    };

    // ------------- The Hooks surface (ALL optional) -------------

    struct Hooks {
        // ============ Actor/Item state ============
        // What weapon class is currently equipped?
        std::function<WeaponClass(EntityID /*eid*/)> get_weapon_class;

        // Per-class base damage scalar, e.g., "Solar","Rift","Verdant","Glacial","Boss","Monster"
        std::function<float(EntityID /*eid*/, const char* /*className*/)> get_class_base;

        // Current actor position/aim if you want the runtime to form rays without extra adapters
        std::function<Vec3(EntityID /*eid*/)>                get_actor_pos;
        std::function<Vec3(EntityID /*eid*/)>                get_actor_forward; // normalized

        // ============ Resources & cooldowns ============
        std::function<bool(EntityID /*eid*/, float /*will_cost*/)>                 spend_will;
        std::function<bool(EntityID /*eid*/, AbilityId /*id*/)>                    on_cooldown;
        std::function<void(EntityID /*eid*/, AbilityId /*id*/, float /*seconds*/)> start_cooldown;

        // ============ Deterministic crits ============
        // Return true if crit occurs (you can seed with (eid, abilityId, tick))
        std::function<bool(EntityID /*eid*/, AbilityId /*id*/, uint64_t /*tick*/, float /*flatBonus*/)> roll_crit;
        // Crit damage multiplier (e.g., 1.5 or 2.0)
        std::function<float()> crit_multiplier;

        // ============ Queries / traces ============
        // Cone query: return targets in arcDeg within rangeM, in front of 'caster'
        std::function<std::vector<EntityID>(EntityID /*caster*/, float /*rangeM*/, float /*arcDeg*/)> query_cone;

        // Radial query around an arbitrary center (use caster pos internally if you prefer)
        std::function<std::vector<RadialHit>(EntityID /*caster*/, Vec3 /*center*/, float /*radiusM*/)> query_radial;

        // Ray/hitscan from→to, ignoring 'ignoreEid' (0 = none)
        std::function<ProjectileImpact(EntityID /*caster*/, Vec3 /*from*/, Vec3 /*to*/, uint32_t /*ignoreEid*/)> raycast;

        // ============ Combat application ============
        std::function<void(EntityID /*src*/, EntityID /*tgt*/, const DamageSpec&)> apply_damage;
        std::function<void(EntityID /*src*/, EntityID /*tgt*/, const DotSpec&)>    apply_dot;      // optional

        // ============ Status operations ============
        std::function<void(EntityID /*tgt*/, StatusId /*id*/, float /*dur*/, float /*data*/)> apply_status;
        std::function<bool(EntityID /*tgt*/, StatusId /*id*/)>                               has_status;
        std::function<void(EntityID /*tgt*/, StatusId /*id*/)>                                remove_status;
        // (Optional) stacking helper (e.g., StaticRift)
        std::function<void(EntityID /*tgt*/, StatusId /*id*/, int /*delta*/)>                 add_remove_stacks;
        std::function<int(EntityID /*tgt*/, StatusId /*id*/)>                                 get_stacks;

        // ============ Visual FX / events ============
        std::function<void(EntityID /*src*/, const AbilityFX&)> push_fx;
        std::function<void(EntityID /*speaker*/, const char* /*line*/)> say;

        // ============ Boss / environment (optional) ============
        // Spawn a hazardous “strip” (e.g., Void Shear rift line) from p0→p1.
        std::function<EnvStripHandle(const char* /*type*/,
            Vec3 /*p0*/, Vec3 /*p1*/,
            float /*widthM*/, float /*durationS*/)> spawn_env_strip;

        // Adjust an existing strip (e.g., widen by mul during Collapse)
        std::function<void(EnvStripHandle /*h*/, float /*widthMul*/)> tweak_env_strip;

        // Detonate a strip (A4 intersection) — server should do the radial + damage application internally
        std::function<void(EnvStripHandle /*h*/, float /*blastRadiusM*/, float /*scalarVsBase*/)> detonate_strip;

        // Boss resource checks (for Inevitable Null override)
        std::function<int(EntityID /*boss*/)>                      get_boss_will;

        // Apply exact flat damage (used by Inevitable Null fixed 250 rule)
        std::function<void(EntityID /*tgt*/, int /*flat*/)>        apply_flat_damage;

        // ============ Utility ============
        // Linear falloff helper is often handy to share (you can ignore this if you have your own)
        static float LinearFalloff(float dist, float radius, float minPctAtEdge) {
            if (radius <= 0.f) return 1.f;
            if (dist <= 0.f)   return 1.f;
            if (dist >= radius) return minPctAtEdge;
            const float t = dist / radius;
            return 1.f - t * (1.f - minPctAtEdge);
        }
    };

    // ------------- minor convenience helpers -------------

    inline WeaponClass weapon_or_default(const Hooks& H, EntityID e, WeaponClass def = WeaponClass::Melee) {
        return H.get_weapon_class ? H.get_weapon_class(e) : def;
    }

    inline bool try_spend(const Hooks& H, EntityID e, float will_cost) {
        return H.spend_will ? H.spend_will(e, will_cost) : true;
    }

    inline bool is_cd(const Hooks& H, EntityID e, AbilityId id) {
        return H.on_cooldown ? H.on_cooldown(e, id) : false;
    }

    inline void start_cd(const Hooks& H, EntityID e, AbilityId id, float sec) {
        if (H.start_cooldown) H.start_cooldown(e, id, sec);
    }


    inline float crit_mul_or_default(const Hooks& H) {
        return H.crit_multiplier ? H.crit_multiplier() : 1.5f;
    }

    inline bool roll_crit_or_false(const Hooks& H, EntityID e, AbilityId id, uint64_t tick, float flatBonus = 0.f) {
        return H.roll_crit ? H.roll_crit(e, id, tick, flatBonus) : false;
    }

    inline float class_base_or(const Hooks& H, EntityID e, const char* className, float def) {
        return H.get_class_base ? H.get_class_base(e, className) : def;
    }

    inline Vec3 actor_pos_or_zero(const Hooks& H, EntityID e) {
        return H.get_actor_pos ? H.get_actor_pos(e) : Vec3{};
    }

    inline Vec3 actor_forward_or_default(const Hooks& H, EntityID e) {
        if (!H.get_actor_forward) return Vec3{ 0,0,1 };
        return H.get_actor_forward(e);
    }

    // --------- tiny Vec3 helpers (optional) ---------

    inline Vec3 v_add(const Vec3& a, const Vec3& b) { return Vec3{ a.x + b.x, a.y + b.y, a.z + b.z }; }
    inline Vec3 v_sub(const Vec3& a, const Vec3& b) { return Vec3{ a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline Vec3 v_mul(const Vec3& a, float s) { return Vec3{ a.x * s, a.y * s, a.z * s }; }
    inline float v_len(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
    inline Vec3 v_norm(const Vec3& a) { float l = v_len(a); return (l > 0.f) ? Vec3{ a.x / l, a.y / l, a.z / l } : Vec3{ 0,0,1 }; }

    // Make a ray endpoint given origin+dir(range). If dir isn’t normalized in your engine, we normalize here.
    inline Vec3 make_ray_to(const Vec3& origin, const Vec3& dir, float range) {
        return v_add(origin, v_mul(v_norm(dir), range));
    }

} // namespace RiftAbilities
