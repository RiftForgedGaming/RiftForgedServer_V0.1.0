// Entity.hpp (Refactored for a Component-Based Design)
#pragma once
#include "../EntityID/EntityID.hpp"
#include <cstdint>

namespace RF {
    using ClientID = uint32_t;
    using ArchetypeID = uint32_t;

    // --- Core Entity Struct (Universal Data) ---
    // This contains the data that EVERY entity in the game world has.
    struct Transform {
        float px{}, py{}, pz{};
        float yaw{};
    };

    struct Entity {
        EntityID    id{};
        ArchetypeID archetype{ 0 };   // A quick way to know the "type" (e.g., Orc Grunt, Human Guard)
        ClientID    owner{ 0 };       // 0 = server-owned
        Transform   xform{};
        uint32_t    physHandle{ 0 };
        uint32_t    flags{ 0 };
        uint16_t    team{ 0 };        // 0=neutral, 1=players, 2=enemies etc.
    };

    // --- Flag Definitions ---
    enum : uint32_t {
        EntFlag_Player = 1u << 0,
        EntFlag_NPC = 1u << 1,
        EntFlag_Monster = 1u << 2,
        EntFlag_Boss = 1u << 3,
		
        // Add other flags as needed...
        EntFlag_Interactable = 1u << 10,
        EntFlag_VAELITH = 1u << 11,
    };


    // --- Core Gameplay Components ---

    // Attached to anything that has health and can be in combat.
    struct StatsComponent {
        int32_t   health{ 250 };
        int32_t   maxHealth{ 250 };
        int32_t   will{ 100 };       // "MP"
        int32_t   maxWill{ 100 };
		int32_t   level{ 0 }; // Every non-RiftForged or non-VAELITH entity should be level 0 and changed from there
        int32_t   strength{ 10 };   
        int32_t   dexterity{ 10 };
        int32_t   willpower{ 10 };
		bool 	isAlive{ true };
    };

    // Attached to anything that can move.
    struct MovementComponent {
        float   moveSpeed{ 5.0f }; // Base speed in units per second
        // You could add things like sprint speed, stamina, etc. here
    };

    // Attached to anything with a visual representation that animates.
    struct AnimationComponent {
        uint16_t state{ 0 }; // Corresponds to an animation state machine
    };


    // --- Specialization Components ---

    // Attached to entities controlled by a player.
    struct PlayerComponent {
        char        name[32]{};
        uint32_t    experience{ 0 };
        uint32_t    resonance{ 0 };  // Special player power/resource
        uint32_t    shimmer{ 0 };    // In-game currency
        bool        unlockedMulticlassing{ false };
        uint32_t    class_ids[4]{ 0 };
        // Player status flags
        bool        isAdmin{ false };
        bool        isModerator{ false };
        bool        isVIP{ false };
    };

    // Attached to entities controlled by AI.
    struct NPCComponent {
        uint32_t    aiType{ 0 };      // 0=passive, 1=hostile, etc.
        uint32_t    lootTableId{ 0 };
        // Could add fields for dialogue trees, patrol routes, etc.
    };

    // Attached to hostile NPCs. Often used alongside NPCComponent.
    struct MonsterComponent {
        uint32_t    difficultyLevel{ 1 }; // 0=easy, 1=medium, 2=hard
		uint32_t    lootTableId{ 0 };
		bool        isElite{ false };
		uint32_t	archetype_id{ 0 }; // To link to specific monster archetypes
		uint32_t    level{ 1 }; // Monsters should have levels to scale with players
		uint32_t	aggroRange{ 10 }; // Distance to detect players
		uint32_t	patrolRouteId{ 0 }; // If 0, no patrol
		bool		canRespawn{ true }; // Whether the monster respawns after being killed
		uint32_t	respawnTimeSec{ 60 }; // Time in seconds to respawn
		bool		isBoss{ false }; // Flag to indicate if this monster is a boss
    };

    // Attached to powerful monsters with special mechanics.
    struct BossComponent {
        uint32_t    raidSize{ 10 };
        uint32_t    specialMechanics{ 0 }; // bitfield for mechanics
        uint32_t    phaseCount{ 1 };
        // VAELITH-specific flags could be part of the specialMechanics bitfield
    };

} // namespace RF