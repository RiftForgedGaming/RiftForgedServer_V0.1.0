#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>

#include "include/RiftShared/Ids.hpp"

namespace RiftAbilities {

    // Canonical IDs (one truth: RF::*)
    using StatusID = RF::StatusID;
    using AbilityID = RF::AbilityID;
    using EntityID = RF::EntityID;
    using Tick = RF::Tick;

    // Static Asserts
    static_assert(std::is_same_v<RiftAbilities::AbilityID, RF::AbilityID>);
    static_assert(std::is_same_v<RiftAbilities::StatusID, RF::StatusID>);

    enum class Audience : uint8_t { Player, Monster, Boss };

    enum class AbilityKind : uint8_t {
        Kinetic,
        Spell,
        Hybrid
    };

    enum class DeliveryKind : uint8_t {
        None = 0,
        MeleeHit,
        Cone,
        Radial,
        Projectile,
        ProjectileGround,
        ProjectileBeacon,
        RayBox,
        ProjectileChain,
        ProjectileLine,
        SelfCast,
        SelfPBAoE,
        PBAoE
    };

    struct DamageBundle {
        float physical = 0.f;
        float radiant = 0.f;
        float shock = 0.f;
        float nature = 0.f;
        float frost = 0.f;
        float voidd = 0.f;
    };

    struct VariantDef {
        DeliveryKind kind = DeliveryKind::None;

        float range_m = 0.f;
        float arc_deg = 0.f;
        float radius_m = 0.f;
        float min_pct = 1.f;

        float speed_ms = 0.f;
        bool  sticky = false;
        bool  instant = false;

        int   pierce_count = 0;
        float pierce_scale = 1.f;

        float burst_radius_m = 0.f;
        float burst_min_pct = 1.f;
    };

    struct RiftstepParams {
        float max_range_m = 6.f;
        float radius_m = 0.45f;
        float height_m = 1.0f;
        float allowed_pen_m = 0.02f;
    };

    struct NativeBinding {
        bool        enabled = false;
        std::string handler_name; // e.g. "BasicAttack", "Riftstep"
    };

    struct StatusInfo {
        StatusID id{ 0 };
        float    base_duration_s{ 0.0f };
    };

    using StatusResolver =
        std::function<std::optional<StatusInfo>(const std::string& name)>;

    StatusResolver MakeStaticStatusResolver();

} // namespace RiftAbilities
