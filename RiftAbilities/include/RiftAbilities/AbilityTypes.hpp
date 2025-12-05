#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>
namespace RiftAbilities {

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
        // add more if/when you actually use them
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
        uint32_t id;              // numeric status ID
        float    base_duration_s; // default duration before overrides
    };

    // Lookup by name -> info (or nullopt)
    using StatusResolver = std::function<std::optional<StatusInfo>(const std::string& name)>;
} // namespace RiftAbilities
