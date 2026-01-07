// =========================================================================
// File: RiftECS/include/RiftECS/RiftComponents/Components.hpp
// Deterministic Hybrid Pass: Logic State (ECS) -> Intent (Velocity) -> Physics (Bullet)
// =========================================================================
#pragma once

#include <cstdint>
#include <cstddef>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Ascension/Ascension.hpp"
#include "include/RiftShared/Entity.hpp"
#include "include/RiftShared/Statuses.hpp"
#include "include/RiftShared/Saves/Inventory/InventorySave.hpp"

namespace RF::ECS {

    // =========================================================================
    // Core Spatial Components (The World Space Truth)
    // =========================================================================

    /**
     * @brief World-Space Transform.
     * In a rebasing system, this holds the high-precision world coordinates.
     */
    struct TransformComponent { RF::Transform xform{}; };

    struct ParentComponent { RF::EntityID parent{}; };
    struct LocalTransformComponent { RF::Transform local{}; };

    /**
     * @brief Spatial Anchor for planetary-scale coordinate stability.
     */
    struct AnchorComponent {
        int32_t cellX{ 0 }, cellY{ 0 }, cellZ{ 0 };
        float   localX{ 0 }, localY{ 0 }, localZ{ 0 };
    };

    // =========================================================================
    // Physics Linkage & Intent (The Bridge Handshake)
    // =========================================================================

    /**
     * @brief Link between ECS Entity and Physics Backend Handle.
     */
    struct PhysicsComponent {
        uint32_t handle{ 0 };
        bool synchronized{ false }; // True if synced from backend this frame
    };

    /**
     * @brief Velocity Intent.
     * Systems write to this; Physics Sync pushes this to the Rigid Body.
     */
    struct VelocityComponent {
        RF::Vec3 linear{ 0,0,0 };
        float angularYaw{ 0 }; // Change in yaw per second
        bool isDirty{ false }; // Signals that physics backend needs update
    };

    enum class BodyKind : uint8_t { None = 0, Dynamic, Kinematic, Static, Trigger };

    struct PhysicsBodyComponent {
        BodyKind kind{ BodyKind::None };
        float mass{ 0.0f };
        float linearDamping{ 0.0f };
        float angularDamping{ 0.0f };
        bool  enableCCD{ false };
    };

    enum class ColliderKind : uint8_t { None = 0, Capsule, Sphere, Box, Mesh, Heightfield };

    struct ColliderComponent {
        ColliderKind kind{ ColliderKind::None };
        float a{ 0 }; // radius or halfExtents.x
        float b{ 0 }; // halfExtents.y
        float c{ 0 }; // halfHeight or halfExtents.z
    };

    // =========================================================================
    // Stats / Modifiers
    // =========================================================================

    struct StatsComponent {
        int32_t health{ 100 };
        int32_t maxHealth{ 100 };
        int32_t will{ 100 };
        int32_t maxWill{ 100 };

        int32_t strength{ 10 };
        int32_t dexterity{ 10 };
        int32_t willpower{ 10 };
        int32_t level{ 0 };
        bool    isAlive{ true };

        RF::ElementalPower power{};
        RF::Resistances    resists{};

        float damageDealtMul{ 1.0f };
        float damageTakenMul{ 1.0f };

        RF::ScalarAugs augs{};
    };

    struct StatusComponent {
        StatusInstance slots[kMaxStatusesPerEntity];
        std::uint8_t   count{ 0 };
    };

    struct ModifierComponent {
        int32_t deltaMaxHealth{ 0 };
        int32_t deltaMaxWill{ 0 };
        int32_t deltaStrength{ 0 };
        int32_t deltaDexterity{ 0 };
        int32_t deltaWillpower{ 0 };

        int32_t deltaSolar{ 0 }, deltaGlacial{ 0 }, deltaVerdant{ 0 }, deltaRift{ 0 }, deltaVoid{ 0 }, deltaUmbral{ 0 };
        int32_t deltaResPhysical{ 0 }, deltaResSolar{ 0 }, deltaResGlacial{ 0 }, deltaResVerdant{ 0 }, deltaResRift{ 0 }, deltaResVoid{ 0 }, deltaResUmbral{ 0 };

        float   deltaDamageDealtMul{ 0.0f };
        float   deltaDamageTakenMul{ 0.0f };

        float   scalarDeltas[RF::kScalarSlotCount]{};
        uint32_t sourceId{ 0 }; // StableId(source)
    };

    struct MovementComponent { float moveSpeed{ 5.0f }; };
    struct AnimationComponent { uint16_t state{ 0 }; };

    // =========================================================================
    // Progression / Player Identity
    // =========================================================================

    struct ProgressionComponent {
        RF::Progression pr{};
        uint16_t class_level[4]{ 0,0,0,0 };
        uint32_t class_experience[4]{ 0,0,0,0 };
    };

    struct PlayerComponent {
        char     name[32]{};
        uint32_t account_id{ 0 };
        uint32_t total_experience{ 0 };
        uint32_t class_ids[4]{ 0,0,0,0 };
        uint16_t skill_points{ 0 };

        RF::WeaponType  currentWeaponType{ RF::WeaponType::Fists };
        RF::GearTier    currentWeaponTier{ RF::GearTier::None };
        RF::OffhandType currentOffhandType{ RF::OffhandType::None };
        RF::GearTier    currentOffhandTier{ RF::GearTier::None };
        RF::GearTier    currentArmorTier{ RF::GearTier::None };

        uint32_t permissions{ 0 };
        uint32_t unlocks{ 0 };
    };

    struct AscensionComponent {
        uint8_t  primaryClass{ 0 };
        uint16_t resonanceLevel{ 1 };
        uint16_t resonanceAvailable{ 0 };
        uint16_t resonanceSpent{ 0 };

        static constexpr uint16_t kNodeCount = RF::kAscensionNodeCount;
        uint8_t nodeRanks[kNodeCount]{};
    };

    // =========================================================================
    // Projectiles (Kinematic/Logical)
    // =========================================================================

    struct ProjectileBallisticComponent {
        RF::EntityID instigator{};
        float speed{ 45.0f };
        float gravity{ -9.81f };
        float drag{ 0.0f };
        float radius{ 0.05f };
        float maxLifetime{ 6.0f };
        bool  pierces{ false };
        int32_t damage{ 25 };

        float life{ 0.0f };
        float vx{ 0 }, vy{ 0 }, vz{ 0 };
    };

    struct ProjectileHitscanComponent {
        RF::EntityID instigator{};
        float maxRange{ 60.0f };
        bool  pierces{ false };
        int32_t damage{ 20 };
    };

    // =========================================================================
    // Currencies (Wallets)
    // =========================================================================

    struct ShimmerWalletComponent {
        uint64_t shimmer{ 0 };
        uint64_t lifetimeEarned{ 0 };
        uint64_t lifetimeSpent{ 0 };
    };

    struct ParticleWalletComponent {
        uint32_t shards[RF::kParticleKindCount]{};
    };

    struct EventWalletComponent {
        uint32_t amounts[RF::kEventCurrencyCount]{};
    };

    // =========================================================================
    // AI / Encounter Logic
    // =========================================================================

    enum class Tier : uint8_t { Shattered = 0, Normal, Elite, Voidtouched, Boss, DungeonBoss, RaidBoss, Special };
    enum class Role : uint8_t { None = 0, Camped, Wandering, Melee, Ranged, Support, Summoner, Event, DungeonMob, RaidMob, EventBoss };

    struct TierRoleComponent {
        Tier tier{ Tier::Normal };
        Role role{ Role::None };
        uint16_t reserved{ 0 };
    };

    struct AiProfileComponent {
        uint32_t preset_id{ 0 };
        float    aggro_radius_m{ 0 };
        float    leash_radius_m{ 0 };
        uint8_t  flags{ 0 };
    };

    struct AbilityLoadoutComponent {
        uint32_t loadout_id{ 0 };
    };

    struct EncounterStateComponent {
        uint32_t encounter_id{ 0 };
        uint16_t phase{ 0 };
        uint16_t subphase{ 0 };
        float    phase_time_s{ 0 };
        uint32_t flags{ 0 };
    };

    // =========================================================================
    // Monster / Boss Definitions
    // =========================================================================

    struct MonsterComponent {
        uint32_t lootTableId{ 0 };
        uint32_t level{ 1 };
        uint32_t patrolRouteId{ 0 };
        bool     canRespawn{ true };
        uint32_t respawnTimeSec{ 60 };
    };

    struct BossComponent {
        uint32_t raidSize{ 10 };
        uint32_t specialMechanics{ 0 };
        uint32_t phaseCount{ 1 };
        RF::Difficulty difficulty{ RF::Difficulty::Normal };
    };

    struct VaelithComponent { RF::Difficulty mode{ RF::Difficulty::Tutorial }; };

    // =========================================================================
    // Networking & Life Cycle
    // =========================================================================

    enum RepFlags : uint32_t {
        Rep_Transform = 1u << 0,
        Rep_Stats = 1u << 1,
        Rep_Anim = 1u << 2,
        Rep_Status = 1u << 3,
        Rep_Progression = 1u << 4,
    };

    struct ReplicationComponent {
        uint32_t flags{ Rep_Transform | Rep_Stats };
        uint32_t lodMask{ 0xFFFFFFFFu };
    };

    struct InventoryComponent
    {
        RF::Inventory::InventorySave save{};

        using EquipMask = std::uint64_t;
        static_assert(RF::Inventory::kEquipSlotCount <= 64, "EquipSlot count exceeds mask width.");

        EquipMask equipEnabledMask{ 0u };
        EquipMask equipLockedMask{ 0u };

        static constexpr EquipMask equip_bit(RF::Inventory::EquipSlot s) noexcept
        {
            return EquipMask(1) << RF::Inventory::to_index(s);
        }
    };

    enum class CombatState : uint8_t { OutOfCombat = 0, InCombat = 1 };

    struct CombatComponent {
        CombatState state{ CombatState::OutOfCombat };
        float timeSinceHostileS{ 0.0f };
        float gcdRemainingS{ 0.0f };
        bool inSafezone{ false };
        float hpRemainder{ 0.0f };
        float willRemainder{ 0.0f };
        uint32_t activeAbilityId{ 0 };
        float castElapsedS{ 0.0f };
        float castMaxS{ 0.0f };
        bool isChanneling{ false };
        uint32_t lastInstigator{ 0 }; // EntityID bits
    };

    /**
     * @brief Dirty tracking for delta snapshots.
     */
    struct DirtyComponent { uint32_t bits{ 0 }; };

} // namespace RF::ECS