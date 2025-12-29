#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <string>
#include "include/RiftAPI/RiftAPI.hpp"

namespace RiftAI {

    enum class MonsterState : uint8_t { Idle = 0, Combat = 1, Returning = 2, Evading = 3 };

    struct MonsterTuning {
        float aoiRadius = 28.f;
        float aggroRadius = 16.f;
        float leashRadius = 32.f;
        float reaggroCooldownS = 8.f;
        float lostTargetTimeoutS = 2.0f;
        float losGraceS = 0.8f;
        float threatDecayPerS = 6.f;
        float evadeHealPerS = 0.15f;
        float resetDelayS = 1.0f;
        bool  isRanged = false;
        float rangedPrefMin = 8.f;
        float rangedPrefMax = 14.f;
    };

    struct ThreatEntry { float threat = 0.f; float lastHitS = 0.f; };

    struct MonsterAI {
        RF::EntityID  self{};
        MonsterState  state = MonsterState::Idle;
        MonsterTuning T{};
        std::string   preset;
        RiftAPI::Vec3 home{};
        RF::EntityID  target{};
        float         lastStateChangeS = 0.f;
        float         lastSeenTargetS = 0.f;
        float         lastSeenLOS_S = 0.f;
        float         lastResetS = -9999.f;

        RiftAPI::API* api = nullptr;
        std::unordered_map<uint32_t, ThreatEntry> threat;

        // Cleaned Attach: No EventBus params
        void Attach(RF::EntityID id, const RiftAPI::Vec3& spawnPos,
            const MonsterTuning& tun, RiftAPI::API* apiRef);

        void OnTick(float dt, float nowS);
        void OnDamaged(RF::EntityID instigator, float amount, float nowS);
        uint8_t AiFlags() const;

    private:
        void setState(MonsterState s, float now);
        void tryAcquire(float now);
        void tickIdle(float now, float dt);
        void tickCombat(float now, float dt);
        void tickReturning(float now, float dt);
        void tickEvading(float now, float dt);
        void fullResetAtHome(float now);
        void softResetThreat();

        bool beyondLeash(const RiftAPI::Vec3& me) const;
        bool inAggroRange(const RiftAPI::Vec3& me) const;
        bool inAOI(const RiftAPI::Vec3& me) const;
        bool hasLOS(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) const;
    };
}