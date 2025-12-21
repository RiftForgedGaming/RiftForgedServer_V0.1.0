// File: RiftTypes/include/RiftShared/Entity.hpp
// Purpose: "GameEnums" / shared gameplay types & lightweight value structs.
// NOTE: Components live in RiftECS/Components/Components.hpp.
// NOTE: Entity identity lives in RiftTypes/RiftShared/EntityMeta.hpp.

#pragma once

#include <cstdint>
#include <cstddef>

#include "Ids.hpp"
#include "Math.hpp"

namespace RF {

    // =========================================================================
    // Shared "game enums" (safe for both client + server)
    // =========================================================================

    enum class WeaponType : uint16_t {
        Fists = 0,
        Sword,
        Axe,
        Maul,
        Daggers,
        Bow,
        Staff,
        Wand,
        BattleRifle,
        PistolsAkimbo
    };

    enum class OffhandType : uint16_t {
        None = 0,
        Shield,
        Torch,
        Orb,
        Book
    };

    enum class GearTier : uint16_t {
        None = 0,
        Common,
        Uncommon,
        Rare,
        Epic,
        Legendary,
        Mythic,
        RiftForged
    };

    enum class Difficulty : uint8_t {
        Tutorial = 0,
        Normal,
        Hard,
        Nightmare
    };

    enum PlayerPerms : uint32_t {
        Perm_Admin = 1u << 0,
        Perm_Moderator = 1u << 1,
        Perm_VIP = 1u << 2
    };

    enum PlayerUnlocks : uint32_t {
        Unlock_AscensionTree = 1u << 0,
        Unlock_Projectile = 1u << 1,
        Unlock_SpecArchetypes = 1u << 2,
        Unlock_Multiclassing = 1u << 3,
        Unlock_RiftForged = 1u << 4
    };


    // =========================================================================
    // Small shared value structs (NOT ECS components)
    // =========================================================================

    struct ElementalPower {
        int32_t solar{ 0 };
        int32_t glacial{ 0 };
        int32_t verdant{ 0 };
        int32_t rift{ 0 };
        int32_t void_{ 0 };
        int32_t umbral{ 0 };
    };

    struct Resistances {
        int32_t physical{ 0 };
        int32_t solar{ 0 };
        int32_t glacial{ 0 };
        int32_t verdant{ 0 };
        int32_t rift{ 0 };
        int32_t void_{ 0 };
        int32_t umbral{ 0 };
    };

    // These slots are used by Stats/Modifiers in RiftECS.
    enum class ScalarSlot : uint8_t {
        // Offense
        BaseDamage = 0,
        CritChance,
        CritMultiplier,
        AntiVoidDamage,

        // Resource economy
        AbilityCost,
        WillRegen,
        StaminaRegen,

        // Tempo & handling
        AttackSpeed,
        CastSpeed,
        ProjectileSpeed,
        Recoil,
        SwapSpeed,
        DrawSmoothness,
        ArrowVelocity,
        MoveSlowWhileDrawing,
        AimSteadiness,
        ParryWindowMs,

        // Movement & utility
        MoveSpeed,
        RiftstepCooldown,
        RiftAmp,
        FireAmp,

        Count
    };

    static constexpr size_t kScalarSlotCount =
        static_cast<size_t>(ScalarSlot::Count);

    struct ScalarAugs {
        // Additive deltas; interpret final multiplier as (1.0f + values[i]).
        float values[kScalarSlotCount]{};
    };

    // Progression is a value-type used by systems and stored in ECS as a component.
    struct Progression {
        uint32_t classId{ 0 };
        uint16_t classLevel{ 0 };
        uint32_t classXP{ 0 };

        uint16_t resonanceLevel{ 1 };
        uint32_t resonanceXP{ 0 };

        uint16_t overLevel{ 0 };

        static uint32_t ClassNeed(uint16_t nextLv) { return 250u + (nextLv - 1) * 150u; }
        static uint32_t ResonanceNeed(uint16_t nextLv) { return 400u + (nextLv - 1) * 250u; }
    };

    // Particles are referenced by wallets and crafting/economy systems.
    enum class ParticleKind : uint8_t {
        Solar = 0,    // SOL
        Verdant,      // VER
        Glacial,      // GLA
        Rift,         // RIF
        VoidPlus,     // VOI
        Vaelith,      // VAE
        Umbral,       // UMB
        Count
    };

    static constexpr size_t kParticleKindCount =
        static_cast<size_t>(ParticleKind::Count);

    enum class EventCurrencyKind : uint8_t {
        SpringEquinoxToken = 0,
        RiftsterBunnyToken,
        Count
    };

    static constexpr size_t kEventCurrencyCount =
        static_cast<size_t>(EventCurrencyKind::Count);

    // Optional: tiny helpers that are safe to keep in a shared header.
    inline constexpr uint32_t ToU32(ParticleKind k) noexcept {
        return static_cast<uint32_t>(k);
    }

    inline constexpr uint32_t ToU32(EventCurrencyKind k) noexcept {
        return static_cast<uint32_t>(k);
    }

} // namespace RF
