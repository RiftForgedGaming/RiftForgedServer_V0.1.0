#pragma once
#include <cstdint>
#include <vector>
#include "include/riftapi/Types.hpp"

namespace RiftAI {
    enum class Faction : uint8_t { Neutral = 0, Players = 1, Monsters = 2 };

    struct AICommon {
        Faction faction{ Faction::Neutral };
        float aggroRange{ 0.f };
        float leashRange{ 25.f };
        RiftAPI::Vec3 homePos{};
        RF::EntityID target{ 0 };
        float losLostTimer{ 0.f };
        float retargetTimer{ 0.f };
    };

    enum class MonsterState : uint8_t { Idle, Wander, Chase, Attack, ReturnHome };
    struct MonsterAI {
        MonsterState state{ MonsterState::Idle };
        float attackRange{ 1.8f };
        float attackCooldown{ 1.0f };
        float cdTimer{ 0.f };
        float wanderTimer{ 0.f };
    };

    struct NPCAI {
        float wanderRadius{ 12.f };
        float avoidAggroRadius{ 8.f };
        float replanTimer{ 0.f };
    };

    struct NavAgent {
        float speed{ 3.5f };
        float turnRate{ 6.0f };
        float radius{ 0.4f };
        std::vector<RiftAPI::Vec3> path;
        int waypoint{ 0 };
        float replanTimer{ 0.f };
    };
}
