// File: include/RiftShared/Abilities/AbilityTypes.hpp
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/StableId.hpp"
namespace RiftAbilities {

    // Canonical IDs (one truth: RF::*)
    using StatusID = RF::StatusID;
    using AbilityID = RF::AbilityID;
    using EntityID = RF::EntityID;
    using Tick = RF::Tick;

    static constexpr AbilityID AID_BasicAttack = RF::Fnv1a32("Basic_Attack");
    static_assert(AID_BasicAttack == 0xAFFBAFB2u);
    
    static constexpr AbilityID AID_Riftstep = RF::Fnv1a32("Riftstep");   
    static_assert(AID_Riftstep == 0x677B0DB4u);
    static constexpr AbilityID AID_Solar_Burst = RF::Fnv1a32("L1_Solar_Burst");
    static_assert(AID_Solar_Burst == 0xA6A2C5ADu);

    static constexpr AbilityID AID_Coronal_Pulse = RF::Fnv1a32("L1_Coronal_Pulse");
    static_assert(AID_Coronal_Pulse == 0xF2C34E2Fu);

    static constexpr AbilityID AID_Sunlance = RF::Fnv1a32("L1_Sunlance");
    static_assert(AID_Sunlance == 0xE26DB2B6u);

    static constexpr AbilityID AID_Sunscorch = RF::Fnv1a32("L3_Sunscorch");
    static_assert(AID_Sunscorch == 0x5AE1B9D5u);

    static constexpr AbilityID AID_Solar_Flare = RF::Fnv1a32("L5_Solar_Flare");
    static_assert(AID_Solar_Flare == 0x7E8DBBDFu);

    static constexpr AbilityID AID_Helios_Lance = RF::Fnv1a32("L7_Helios_Lance");
    static_assert(AID_Helios_Lance == 0xF046B27Bu);

    static constexpr AbilityID AID_RiftSurge_Inner_Radiance = RF::Fnv1a32("L9_RiftSurge_Inner_Radiance");
    static_assert(AID_RiftSurge_Inner_Radiance == 0xAC2971CFu);

    static constexpr AbilityID AID_Cornerstone_Divine_Radiance = RF::Fnv1a32("L20_Cornerstone_Divine_Radiance");
    static_assert(AID_Cornerstone_Divine_Radiance == 0x23473C1Eu);

    static constexpr AbilityID AID_Unstable_Strike = RF::Fnv1a32("L1_Unstable_Strike");
    static_assert(AID_Unstable_Strike == 0xC0E1CE6Au);

    static constexpr AbilityID AID_Flux_Pulse = RF::Fnv1a32("L1_Flux_Pulse");
    static_assert(AID_Flux_Pulse == 0xF27CEDDAu);

    static constexpr AbilityID AID_Phase_Shear = RF::Fnv1a32("L1_Phase_Shear");
    static_assert(AID_Phase_Shear == 0x1DCF64B0u);

    static constexpr AbilityID AID_Rift_Surge = RF::Fnv1a32("L3_Rift_Surge");
    static_assert(AID_Rift_Surge == 0x3D80C0A7u);

    static constexpr AbilityID AID_Rift_Jolt = RF::Fnv1a32("L5_Rift_Jolt");
    static_assert(AID_Rift_Jolt == 0xD6F638E6u);

    static constexpr AbilityID AID_Nucleic_Storm = RF::Fnv1a32("L7_Nucleic_Storm");
    static_assert(AID_Nucleic_Storm == 0x4D181560u);

    static constexpr AbilityID AID_Rift_Overload = RF::Fnv1a32("L9_Rift_Overload");
    static_assert(AID_Rift_Overload == 0xF40379BBu);

    static constexpr AbilityID AID_Galvanic_Instability = RF::Fnv1a32("L20_Galvanic_Instability");
    static_assert(AID_Galvanic_Instability == 0x1F7B293Eu);

    static constexpr AbilityID AID_Briar_Lash = RF::Fnv1a32("L1_Briar_Lash");
    static_assert(AID_Briar_Lash == 0xEC440496u);

    static constexpr AbilityID AID_Brambleburst = RF::Fnv1a32("L1_Brambleburst");
    static_assert(AID_Brambleburst == 0x965B8CFCu);

    static constexpr AbilityID AID_Heartroot_Spike = RF::Fnv1a32("L1_Heartroot_Spike");
    static_assert(AID_Heartroot_Spike == 0x3DA1FCDCu);

    static constexpr AbilityID AID_Embrace_of_the_Grove = RF::Fnv1a32("L3_Embrace_of_the_Grove");
    static_assert(AID_Embrace_of_the_Grove == 0x27FC12CEu);

    static constexpr AbilityID AID_Verdant_Bolt = RF::Fnv1a32("L5_Verdant_Bolt");
    static_assert(AID_Verdant_Bolt == 0x866A7E59u);

    static constexpr AbilityID AID_Vitality_Current = RF::Fnv1a32("L7_Vitality_Current");
    static_assert(AID_Vitality_Current == 0xD8D4E801u);

    static constexpr AbilityID AID_Heart_of_the_Wildwood = RF::Fnv1a32("L9_Heart_of_the_Wildwood");
    static_assert(AID_Heart_of_the_Wildwood == 0x3CC15EE1u);

    static constexpr AbilityID AID_Arctic_Laceration = RF::Fnv1a32("L1_Arctic_Laceration");
    static_assert(AID_Arctic_Laceration == 0x792F46C8u);

    static constexpr AbilityID AID_Rimeburst = RF::Fnv1a32("L1_Rimeburst");
    static_assert(AID_Rimeburst == 0x3B500912u);

    static constexpr AbilityID AID_Glacier_Spike = RF::Fnv1a32("L1_Glacier_Spike");
    static_assert(AID_Glacier_Spike == 0xE675D155u);

    static constexpr AbilityID AID_Ice_Barricade = RF::Fnv1a32("L3_Ice_Barricade");
    static_assert(AID_Ice_Barricade == 0x2DFC24E8u);

    static constexpr AbilityID AID_Chilling_Touch = RF::Fnv1a32("L5_Chilling_Touch");
    static_assert(AID_Chilling_Touch == 0xB31313EDu);

    static constexpr AbilityID AID_Glacial_Lock = RF::Fnv1a32("L7_Glacial_Lock");
    static_assert(AID_Glacial_Lock == 0xBECB6EA2u);

    static constexpr AbilityID AID_Winters_Bulwark = RF::Fnv1a32("L9_Winters_Bulwark");
    static_assert(AID_Winters_Bulwark == 0x92C05F28u);

    static constexpr AbilityID AID_Regenerate = RF::Fnv1a32("Regenerate");
    static_assert(AID_Regenerate == 0xD5D8A4CFu);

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
