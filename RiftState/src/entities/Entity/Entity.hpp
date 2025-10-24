// Entity.hpp (Component-Based Design — cleaned)
#pragma once
#include <atomic>                     // <-- needed for EntityIdGen
#include "../EntityID/EntityID.hpp"
#include <cstdint>

namespace RF {

    using ClientID = uint32_t;
    using ArchetypeID = uint32_t;

    // -------- Wire / Network ID (what clients see) --------
    using NetEntityID = uint32_t;
    static constexpr NetEntityID kProjectileBit = 0x8000'0000u;
    static constexpr NetEntityID kCounterMask = 0x7FFF'FFFFu;

    struct NetIdGen {
        std::atomic<uint32_t> nextCounter{ 1 }; // 0 is reserved
        NetEntityID makeActor() { uint32_t c = nextCounter.fetch_add(1) & kCounterMask; if (!c) c = nextCounter.fetch_add(1) & kCounterMask; return c; }
        NetEntityID makeProjectile() { uint32_t c = nextCounter.fetch_add(1) & kCounterMask; if (!c) c = nextCounter.fetch_add(1) & kCounterMask; return c | kProjectileBit; }
    };
    inline bool IsProjectile(NetEntityID nid) { return (nid & kProjectileBit) != 0; }
    inline bool IsActorLike(NetEntityID nid) { return (nid & kProjectileBit) == 0; }

    // ---------------- Enums & Bitmasks ----------------
    enum class WeaponType : uint16_t { Fists = 0, Sword, Axe, Maul, Daggers, Bow, Staff, Wand, BattleRifle, PistolsAkimbo };
    enum class OffhandType : uint16_t { None = 0, Shield, Torch, Orb, Book };
    enum class GearTier : uint16_t { None = 0, Common, Uncommon, Rare, Epic, Legendary, Mythic, RiftForged };
    enum class Difficulty : uint8_t { Tutorial = 0, Normal, Hard, Nightmare };

    enum PlayerPerms : uint32_t { Perm_Admin = 1u << 0, Perm_Moderator = 1u << 1, Perm_VIP = 1u << 2 };
    enum PlayerUnlocks : uint32_t { Unlock_AscensionTree = 1u << 0, Unlock_Projectile = 1u << 1, Unlock_SpecArchetypes = 1u << 2, Unlock_Multiclassing = 1u << 3, Unlock_RiftForged = 1u << 4 };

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
    struct Transform { float px{}, py{}, pz{}; float yaw{}; };

    struct Entity {
        RF::EntityID id{};        // ECS handle (slot+gen)
        NetEntityID  netId{ 0 };    // network-visible ID (top bit=projectile)
        ArchetypeID  archetype{ 0 };
        ClientID     owner{ 0 };      // 0 = server-owned
        Transform    xform{};
        uint32_t     physHandle{ 0 };
        uint32_t     flags{ 0 };      // quick hot checks; identity via components
        uint16_t     team{ 0 };       // 0=neutral, 1=players, 2=enemies
    };

    // ---------------- Core Gameplay Components ----------------
    struct StatsComponent {
        int32_t health{ 250 }, maxHealth{ 500 };
        int32_t will{ 100 }, maxWill{ 150 };
        int32_t strength{ 10 }, dexterity{ 10 }, willpower{ 10 };
        int32_t level{ 0 };
        bool    isAlive{ true };
    };

    struct MovementComponent { float moveSpeed{ 5.0f }; };

    struct AnimationComponent { uint16_t state{ 0 }; };

    struct PlayerComponent {
        char     name[32]{}; uint32_t account_id{ 0 }; uint32_t shimmer{ 0 };
        uint32_t total_experience{ 0 }, resonance_level{ 0 };
        uint32_t class_ids[4]{ 0 }; uint16_t class_level[4]{ 0 }; uint16_t class_experience[4]{ 0 };
        uint16_t skill_points{ 0 };
        WeaponType  currentWeaponType{ WeaponType::Fists };
        GearTier    currentWeaponTier{ GearTier::None };
        OffhandType currentOffhandType{ OffhandType::None };
        GearTier    currentOffhandTier{ GearTier::None };
        GearTier    currentArmorTier{ GearTier::None };
        uint32_t  equippedItemIDs[10]{ 0 };
        uint32_t  inventoryItemIDs[100]{ 0 };
        uint32_t  permissions{ 0 }; // PlayerPerms
        uint32_t  unlocks{ 0 };     // PlayerUnlocks
    };

    // Ballistic (persistent entity)
    struct ProjectileBallistic {
        RF::EntityID instigator{};
        float speed{ 45.0f }, gravity{ -9.81f }, drag{ 0.0f }, radius{ 0.05f };
        float maxLifetime{ 6.0f };
        bool  pierces{ false };
        int32_t damage{ 25 };
        float life{ 0.0f }, vx{}, vy{}, vz{};
    };

    // Hitscan (no persistent entity; visual-only event)
    struct ProjectileHitscan {
        RF::EntityID instigator{};
        float maxRange{ 60.0f };
        bool  pierces{ false };
        int32_t damage{ 20 };
    };

    struct MonsterComponent {
        uint32_t difficultyLevel{ 1 }, lootTableId{ 0 }, archetype_id{ 0 }, level{ 1 }, aggroRange{ 15 }, patrolRouteId{ 0 };
        bool     canRespawn{ true }; uint32_t respawnTimeSec{ 60 };
    };

    struct BossComponent { uint32_t raidSize{ 10 }, specialMechanics{ 0 }, phaseCount{ 1 }; Difficulty difficulty{ Difficulty::Normal }; };
    struct VaelithComponent { Difficulty mode{ Difficulty::Tutorial }; };
}
