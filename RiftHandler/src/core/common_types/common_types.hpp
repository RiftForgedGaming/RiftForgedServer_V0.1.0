#pragma once
#include <cstdint>

namespace RiftHandler::Shared {

#pragma pack(push, 1)

    // --- Core Math Structs ---
    struct Vec3 {
        float x{ 0 }, y{ 0 }, z{ 0 };
    };

    struct Quaternion {
        float x{ 0 }, y{ 0 }, z{ 0 }, w{ 1 };
    };

    struct AnimState {
        uint16_t current_anim_id{ 0 }; // e.g. idle, run, attack
        uint16_t blend_state{ 0 };     // blend tree index or transition state
        float    blend_weight{ 0.0f }; // optional, for smooth transitions
    };

    // --- Enums ---

    enum class DamageType : uint8_t {
        None = 0,
        Physical,
        Radiant,
        Frost,
        Lightning,
        Necrotic,
        Void,
        Cosmic,
        Poison,
        Nature,
        Aetherial
    };

    enum class AnimationState : uint32_t {
        Idle = 0,
        Walking,
        Running,
        Rifting_Start,
        Rifting_Travel,
        Rifting_End,
        Attacking_Primary,
        Stunned,
        Dead,
        Frozen
    };

    enum class StunSeverity : uint8_t {
        None = 0,
        Light,
        Medium,
        Heavy,
        Root
    };

    enum class OperationResultCode : int16_t {
        Success = 0,
        Error_Generic = -1,
        Error_NotFound = -2,
        Error_PermissionDenied = -3,
        Error_InvalidParameters = -4,
        Error_NotEnoughResources_Will = -10,
        Error_NotEnoughResources_Shimmer = -11,
        Error_CooldownActive = -12
    };

    enum class StatusEffectCategory : uint32_t {
        None = 0,

        // Crowd Control (Debuffs)
        Stun_Generic = 1, Stun_SolarDetonation = 2,
        Freeze_Generic = 10, Root_Generic = 11,
        Slow_Movement = 20, Slow_AttackSpeed = 21, Slow_CastSpeed = 22,
        MovementDelay_Generic = 25, AbilityCooldownDelay = 30,
		CC_Rooted = 40, CC_Silenced = 41, CC_Stunned = 42, CC_Frozen = 43,
        // Damage Over Time (Debuffs)
        DoT_Physical = 50, DoT_Radiant = 51, DoT_Frost = 52, DoT_Lightning = 53,
        DoT_Necrotic = 54, DoT_Void = 55, DoT_Cosmic = 56, DoT_Poison = 57, DoT_Nature = 58, DoT_Aetherial = 59,

        // Vulnerability / Perception (Debuffs)
        Debuff_DefenseReduction_Generic = 100, Debuff_ElementalResistanceReduction = 101,
        Debuff_AbilityEffectivenessReduction = 102, Debuff_HealingReduction = 103,
        MarkedForDamage_Generic = 110, Debuff_AwarenessReduced = 111, Debuff_DistractedByDecoy = 112,

        // Offensive Buffs
        Buff_AttackPowerIncrease = 200, Buff_AbilityPowerIncrease = 201, Buff_AttackSpeedIncrease = 202,
        Buff_CastSpeedIncrease = 203, Buff_CriticalHitChanceIncrease = 204, Buff_CriticalHitDamageIncrease = 205,
        Buff_LifestealIncrease = 206, Buff_BonusDamageProc = 207, Buff_DamageReflection = 208,
        Buff_ExecuteInstantAttack = 209, Buff_AbilityDoubleCast = 210,

        // Defensive Buffs
        Buff_DamageReduction_Generic = 300, Buff_DamageAbsorption_Shield = 301, Buff_MaxHPArmorIncrease = 302,
        Buff_ElementalResistanceIncrease = 303, Buff_StatusEffectResistance = 304, Buff_CCImmunity = 305,
        Buff_PhasingInvulnerability = 306, Buff_HealingIncrease = 307, Buff_HealOverTime_Generic = 308,

        // Movement & Utility Buffs
        Buff_MovementSpeedIncrease = 400, Buff_DodgeEnhancement = 401, Buff_Stealth = 402, Buff_MovementAcceleration = 403,

        // Resource Buffs
        Buff_EnergyCostReduction = 500, Buff_EnergyRecoveryIncrease = 501, Buff_EnergyRefundOnCast = 502, Buff_PassiveHPRecoveryIncrease = 503,

        // Special / Mechanics Triggers
        Effect_ChilledGround = 600, Effect_CooldownReset_Movement = 601, Effect_CooldownReset_Abilities = 602
    };

    // --- Data Structs ---

    struct DamageInstance {
        int32_t    amount{ 0 };
        DamageType type{ DamageType::None };
        bool       is_crit{ false };
    };

    struct StunInstance {
        StunSeverity severity{ StunSeverity::None };
        uint32_t     duration_ms{ 0 };
    };

    struct BasicItemDescriptor {
        uint32_t item_definition_id{ 0 };
        uint32_t quantity{ 0 };
    };
    //chat
    enum class Channel : uint8_t {
        Local = 0,   // spatial / proximity (e.g., 50m)
        Global = 1,   // world
        Party = 2,   // group/party
        Whisper = 3,   // direct player
        Guild = 4,
        System = 5    // server/system broadcast
    };

    struct SenderInfo {
        uint64_t userId{ 0 };      // account
        uint64_t charId{ 0 };      // character
        uint64_t entityId{ 0 };    // in-world entity if any
        // (Optional) name strings can be added later via identity cache
    };
#pragma pack(pop)

} // namespace RiftHandler::Shared
