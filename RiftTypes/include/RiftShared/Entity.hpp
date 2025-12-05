// Entity.hpp (Component-Based Design — cleaned)
#pragma once
#include <atomic>
#include <cstdint>
#include <cstddef> 
#include "Ids.hpp"
#include "Math.hpp"

namespace RF {

    using ClientID = uint32_t;
    using ArchetypeID = uint32_t;

    // -------- Wire / Network ID (what clients see) --------
    using NetEntityID = uint32_t;
    static constexpr NetEntityID kProjectileBit = 0x8000'0000u;
    static constexpr NetEntityID kCounterMask = 0x7FFF'FFFFu;

    struct NetIdGen {
        std::atomic<uint32_t> nextCounter{ 1 }; // 0 is reserved

        NetEntityID makeActor() {
            uint32_t c = nextCounter.fetch_add(1) & kCounterMask;
            if (!c) c = nextCounter.fetch_add(1) & kCounterMask;
            return c;
        }

        NetEntityID makeProjectile() {
            uint32_t c = nextCounter.fetch_add(1) & kCounterMask;
            if (!c) c = nextCounter.fetch_add(1) & kCounterMask;
            return c | kProjectileBit;
        }
    };

    inline bool IsProjectile(NetEntityID nid) { return (nid & kProjectileBit) != 0; }
    inline bool IsActorLike(NetEntityID nid) { return (nid & kProjectileBit) == 0; }

    // ---------------- Enums & Bitmasks ----------------
    enum class WeaponType : uint16_t { Fists = 0, Sword, Axe, Maul, Daggers, Bow, Staff, Wand, BattleRifle, PistolsAkimbo };
    enum class OffhandType : uint16_t { None = 0, Shield, Torch, Orb, Book };
    enum class GearTier : uint16_t { None = 0, Common, Uncommon, Rare, Epic, Legendary, Mythic, RiftForged };
    enum class Difficulty : uint8_t { Tutorial = 0, Normal, Hard, Nightmare };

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

    enum EntityFlags : uint32_t {
        EntFlag_Player = 1u << 0,
        EntFlag_NPC = 1u << 1,
        EntFlag_Monster = 1u << 2,
        EntFlag_Boss = 1u << 3,
        EntFlag_Interactable = 1u << 10,
        EntFlag_VAELITH = 1u << 11,
        EntFlag_Projectile = 1u << 12, // server convenience only
    };

    // ---------------- Core Entity & Transform ----------------


    struct Entity {
        EntityID id{};
        NetEntityID  netId{ 0 };
        ArchetypeID  archetype{ 0 };
        ClientID     owner{ 0 };   // 0 = server-owned
        Transform    xform{};
        uint32_t     physHandle{ 0 };
        uint32_t     flags{ 0 };
        uint16_t     team{ 0 };    // 0=neutral, 1=players, 2=enemies
    };

    // ---------------- Canonical Stat Axes ----------------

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

    enum class ScalarSlot : uint8_t {
        // Offense
        BaseDamage = 0,   // base_dmg_bias
        CritChance,       // crit_chance
        CritMultiplier,   // if you ever want to push it
        AntiVoidDamage,   // anti_void or vs-void style scalars

        // Resource economy
        AbilityCost,      // stamina_cost / will_cost_reduction
        WillRegen,        // will_regeneration_small
        StaminaRegen,     // if/when stamina exists

        // Tempo & handling
        AttackSpeed,          // attack_speed_small
        CastSpeed,            // cast_speed_small / rift_channelling_small
        ProjectileSpeed,      // projectile_speed(+_small)
        Recoil,               // recoil / recoil_reduction_small
        SwapSpeed,            // swap_speed
        DrawSmoothness,       // draw_smoothness
        ArrowVelocity,        // arrow_velocity
        MoveSlowWhileDrawing, // movement_slow_while_drawing
        AimSteadiness,        // aim_steadiness
        ParryWindowMs,        // parry_window (ms)

        // Movement & utility
        MoveSpeed,        // global movespeed if you want it here
        RiftstepCooldown, // riftstep_cooldown_small
        RiftAmp,          // rift_amp
        FireAmp,          // fire_amp_small (~Solar amp)

        Count
    };

    static constexpr size_t kScalarSlotCount = static_cast<size_t>(ScalarSlot::Count);

    struct ScalarAugs {
        // Interpreted as additive deltas into a base of 0.
        // Final multiplier in your resolver is typically: 1.0f + values[slot].
        float values[kScalarSlotCount]{};
    };

    // ---------------- Core Gameplay Components ----------------

    struct StatsComponent {
        // Vitals
        int32_t health{ 250 };
        int32_t maxHealth{ 2500 };   // your old default, left intact
        int32_t will{ 100 };
        int32_t maxWill{ 100 };

        // Core attributes
        int32_t strength{ 10 };
        int32_t dexterity{ 10 };
        int32_t willpower{ 10 };
        int32_t level{ 0 };
        bool    isAlive{ true };

        // Elemental axes
        ElementalPower power{};
        Resistances    resists{};

        // Global damage scalars
        float damageDealtMul{ 1.0f };   // multiplies outgoing damage
        float damageTakenMul{ 1.0f };   // multiplies incoming damage

        // Scalar slots (attack speed, cast speed, cooldown helpers, etc.)
        ScalarAugs augs{};
    };

    struct ModifierComponent {
        // Flat base stat deltas
        int32_t deltaMaxHealth{ 0 };
        int32_t deltaMaxWill{ 0 };
        int32_t deltaStrength{ 0 };
        int32_t deltaDexterity{ 0 };
        int32_t deltaWillpower{ 0 };

        // Elemental power deltas
        int32_t deltaSolar{ 0 };
        int32_t deltaGlacial{ 0 };
        int32_t deltaVerdant{ 0 };
        int32_t deltaRift{ 0 };
        int32_t deltaVoid{ 0 };
        int32_t deltaUmbral{ 0 };

        // Resist deltas
        int32_t deltaResPhysical{ 0 };
        int32_t deltaResSolar{ 0 };
        int32_t deltaResGlacial{ 0 };
        int32_t deltaResVerdant{ 0 };
        int32_t deltaResRift{ 0 };
        int32_t deltaResVoid{ 0 };
        int32_t deltaResUmbral{ 0 };

        // Global multiplicative deltas (additive into final multiplier, i.e. +0.10 => +10%)
        float   deltaDamageDealtMul{ 0.0f };
        float   deltaDamageTakenMul{ 0.0f };

        // Scalar aug deltas (attack speed, cast speed, recoil, etc.)
        float   scalarDeltas[kScalarSlotCount]{};

        // Optional bookkeeping: which item / ascension node / buff added this
        uint32_t sourceId{ 0 };
    };

    struct MovementComponent {
        float moveSpeed{ 5.0f };
    };

    struct AnimationComponent {
        uint16_t state{ 0 };
    };

    struct Progression {
        uint32_t classId{ 0 };
        uint16_t classLevel{ 0 };
        uint32_t classXP{ 0 };

        uint16_t resonanceLevel{ 1 };
        uint32_t resonanceXP{ 0 };

        uint16_t overLevel;

        static uint32_t ClassNeed(uint16_t nextLv) { return 250u + (nextLv - 1) * 150u; }
        static uint32_t ResonanceNeed(uint16_t nextLv) { return 400u + (nextLv - 1) * 250u; }
    };

    struct PlayerComponent {
        char     name[32]{};
        uint32_t account_id{ 0 };
        uint32_t shimmer{ 0 };

        uint32_t total_experience{ 0 };
        uint32_t resonance_level{ 0 };

        uint32_t class_ids[4]{ 0,0,0,0 };
        uint16_t class_level[4]{ 0,0,0,0 };
        uint16_t class_experience[4]{ 0,0,0,0 };

        uint16_t skill_points{ 0 };

        WeaponType  currentWeaponType{ WeaponType::Fists };
        GearTier    currentWeaponTier{ GearTier::None };
        OffhandType currentOffhandType{ OffhandType::None };
        GearTier    currentOffhandTier{ GearTier::None };
        GearTier    currentArmorTier{ GearTier::None };

        uint32_t equippedItemIDs[10]{};
        uint32_t inventoryItemIDs[100]{};

        uint32_t permissions{ 0 }; // PlayerPerms
        uint32_t unlocks{ 0 };     // PlayerUnlocks
    };
    struct AscensionComponent {
        uint8_t  primaryClass;       // 0=None, 1=Solar, 2=Frost, 3=Verdant, 4=Rift
        uint16_t resonanceLevel;     // RL (the Γ thing)
        uint16_t resonanceAvailable; // unspent RP
        uint16_t resonanceSpent;     // bookkeeping

        // For now: one rank per node. You already have 96 nodes.
        // Fixed-size keeps it deterministic and cache-friendly.
        static constexpr uint16_t kNodeCount = 96;
        uint8_t  nodeRanks[kNodeCount]{};   // 0..maxRank per node
    };

    struct ProjectileBallistic {
        RF::EntityID instigator{};
        float speed{ 45.0f };
        float gravity{ -9.81f };
        float drag{ 0.0f };
        float radius{ 0.05f };
        float maxLifetime{ 6.0f };
        bool  pierces{ false };
        int32_t damage{ 25 };
        float life{ 0.0f }, vx{}, vy{}, vz{};
    };

    struct ProjectileHitscan {
        RF::EntityID instigator{};
        float maxRange{ 60.0f };
        bool  pierces{ false };
        int32_t damage{ 20 };
    };
    // Maps 1:1 to particles.v1: SOL, VER, GLA, RIF, VOI, VAE, UMB
    enum class ParticleKind : uint8_t {
        Solar = 0,      // SOL
        Verdant,        // VER
        Glacial,        // GLA
        Rift,           // RIF
        VoidPlus,       // VOI
        Vaelith,        // VAE
        Umbral,         // UMB
        Count
    };

    struct ShimmerWalletComponent {
        // Main in-world currency. 64-bit to be future-proof.
        uint64_t shimmer{ 0 };

        // Optional telemetry if you care later:
         uint64_t lifetimeEarned{0};
         uint64_t lifetimeSpent{0};
    };

    static constexpr size_t kParticleKindCount =
        static_cast<size_t>(ParticleKind::Count);

    // Character-level wallet of raw triad shards
    struct ParticleWalletComponent {
        // “How many shards of each triad do I own?”
        // Interpret as whole units; overload system will turn these
        // into % budgets according to your JSON formulas + RL.
        uint32_t shards[kParticleKindCount]{};
    };

    inline uint32_t GetParticles(const ParticleWalletComponent& w, ParticleKind k) {
        return w.shards[static_cast<size_t>(k)];
    }

    inline void GrantParticles(ParticleWalletComponent& w, ParticleKind k, uint32_t amt) {
        auto& slot = w.shards[static_cast<size_t>(k)];
        slot += amt;
    }

    inline bool TrySpendParticles(ParticleWalletComponent& w, ParticleKind k, uint32_t amt) {
        auto& slot = w.shards[static_cast<size_t>(k)];
        if (slot < amt) return false;
        slot -= amt;
        return true;
    }
    enum class EventCurrencyKind : uint8_t {
        SpringEquinoxToken = 0,
        RiftsterBunnyToken,
        // future: WinterSolstice, AnniversaryShard, etc.
        Count
    };

    static constexpr size_t kEventCurrencyCount =
        static_cast<size_t>(EventCurrencyKind::Count);

    struct EventWalletComponent {
        uint32_t amounts[kEventCurrencyCount]{};
    };

    inline uint32_t GetEventCurrency(
        const EventWalletComponent& w, EventCurrencyKind k)
    {
        return w.amounts[static_cast<size_t>(k)];
    }

    inline bool TrySpendEventCurrency(
        EventWalletComponent& w, EventCurrencyKind k, uint32_t amt)
    {
        auto& slot = w.amounts[static_cast<size_t>(k)];
        if (slot < amt) return false;
        slot -= amt;
        return true;
    }

    inline void GrantEventCurrency(
        EventWalletComponent& w, EventCurrencyKind k, uint32_t amt)
    {
        auto& slot = w.amounts[static_cast<size_t>(k)];
        slot += amt;
    }

    struct MonsterComponent {
        uint32_t difficultyLevel{ 1 };
        uint32_t lootTableId{ 0 };
        uint32_t archetype_id{ 0 };
        uint32_t level{ 1 };
        uint32_t aggroRange{ 15 };
        uint32_t patrolRouteId{ 0 };
        bool     canRespawn{ true };
        uint32_t respawnTimeSec{ 60 };
    };

    struct BossComponent {
        uint32_t   raidSize{ 10 };
        uint32_t   specialMechanics{ 0 };
        uint32_t   phaseCount{ 1 };
        Difficulty difficulty{ Difficulty::Normal };
    };

    struct VaelithComponent {
        Difficulty mode{ Difficulty::Tutorial };
    };

} // namespace RF
