#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <optional>

#include "RiftState.hpp"
#include "RiftPhys/RiftPhysAPI.hpp"
#include "src/core/common_types/common_types.hpp" // Shared::Vec3

// If you already have this, keep it; otherwise this fallback is safe.
#include "AbilityIds.hpp" // expected to define AbilityId enum
using namespace RiftHandler;

namespace RiftAbilities {

    // Weapon “class” for delivery logic
    enum class WeaponClass : uint8_t { Melee, Gun, Bow, Implement };

    // Damage flags (bitmask) — keep tiny and generic
    enum : uint32_t {
        Dmg_Physical = 1u << 0,
        Dmg_Radiant = 1u << 1,
        Dmg_Frost = 1u << 2,
        Dmg_Poison = 1u << 3,
    };

    // Damage / DoT specs sent into your Combat layer
    struct DamageSpec {
        uint32_t flags = Dmg_Physical;
        float    amount = 0.f;           // flat scalar for now
        std::string source_tag;          // e.g. "SolarBurst"
    };

    struct DotSpec {
        uint32_t flags = Dmg_Radiant;
        float    dps = 0.f;
        float    duration_s = 0.f;
        std::string source_tag;          // e.g. "Sunscorch"
    };

    // Minimal ability telemetry for effects — optional
    struct AbilityFX {
        Shared::Vec3 origin{};
        Shared::Vec3 impact{};
        std::string  vfx_id;             // “solar_burst_hit”, etc.
    };

    // Hooks the server provides (via an adapter) — all optional.
    // If a hook is unset, the call is skipped (no-op).
    struct Hooks {
        // Query: what is the player’s weapon class right now?
        std::function<WeaponClass(RF::EntityID)> get_weapon_class;

        // Resources / cooldowns
        std::function<bool(RF::EntityID /*eid*/, float /*will_cost*/)> spend_will;
        std::function<bool(RF::EntityID /*eid*/, AbilityId /*id*/)>     on_cooldown;
        std::function<void(RF::EntityID /*eid*/, AbilityId /*id*/, float /*seconds*/)> start_cooldown;

        // Combat application
        std::function<void(RF::EntityID /*src*/, RF::EntityID /*tgt*/, const DamageSpec&)> apply_damage;
        std::function<void(RF::EntityID /*src*/, RF::EntityID /*tgt*/, const DotSpec&)>    apply_dot;

        // Optional FX relay (e.g., multicast VFX events)
        std::function<void(RF::EntityID /*src*/, const AbilityFX&)> push_fx;
    };

    // Convenience helpers
    inline WeaponClass weapon_or_default(const Hooks& H, RF::EntityID eid, WeaponClass def = WeaponClass::Melee) {
        return H.get_weapon_class ? H.get_weapon_class(eid) : def;
    }
    inline bool try_spend(const Hooks& H, RF::EntityID eid, float will_cost) {
        return H.spend_will ? H.spend_will(eid, will_cost) : true;
    }
    inline bool is_cd(const Hooks& H, RF::EntityID eid, AbilityId id) {
        return H.on_cooldown ? H.on_cooldown(eid, id) : false;
    }
    inline void start_cd(const Hooks& H, RF::EntityID eid, AbilityId id, float sec) {
        if (H.start_cooldown) H.start_cooldown(eid, id, sec);
    }

} // namespace RiftAbilities
