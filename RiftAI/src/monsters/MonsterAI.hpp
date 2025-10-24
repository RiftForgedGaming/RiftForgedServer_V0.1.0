// MonsterAI.hpp: AI "brain" for NPC monsters, with events, states, and tuning.
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <string>

#include "include/RiftEventBus/RiftEventBus.hpp" // RFB::EventBus, RFB::Stage
#include "include/RiftAPI/RiftAPI.hpp"           // Adapter surface

namespace RiftAI {

    // ---------------- Events (payloads copied onto the bus) ----------------
    struct MonsterStateEvt { RF::EntityID self; uint8_t state; };
    struct MonsterAggroEvt { RF::EntityID self; RF::EntityID target; };
    struct MonsterLeashEvt { RF::EntityID self; RF::EntityID target; RiftAPI::Vec3 home; };
    struct MonsterAttackIntentEvt { RF::EntityID self; RF::EntityID target; };

    // Small numeric type IDs for your EventBus (per-stage type table)
    enum : uint16_t {
        EVT_MONSTER_STATE = 1,
        EVT_MONSTER_AGGRO = 2,
        EVT_MONSTER_LEASH = 3,
        EVT_MONSTER_ATTACK_INT = 4,
    };

    enum class MonsterState : uint8_t { Idle = 0, Combat = 1, Returning = 2, Evading = 3 };

    // ---------------- Data-driven tuning ----------------
    struct MonsterTuning {
        float aoiRadius = 28.f;
        float aggroRadius = 16.f;
        float leashRadius = 32.f;
        float reaggroCooldownS = 8.f;
        float lostTargetTimeoutS = 2.0f;
        float losGraceS = 0.8f;
        float threatDecayPerS = 6.f;
        float evadeHealPerS = 0.15f; // reserved; no-op if API lacks heal
        float resetDelayS = 1.0f;

        bool  isRanged = false;
        float rangedPrefMin = 8.f;
        float rangedPrefMax = 14.f;
    };

    struct ThreatEntry { float threat = 0.f; float lastHitS = 0.f; };

    // ---------------- Brain (one per NPC) ----------------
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

        // Optional: staged bus
        RFB::EventBus* bus = nullptr;
        uint16_t        producerId = 0; // per-module/thread id for deterministic ordering

        std::unordered_map<uint32_t, ThreatEntry> threat;

        void Attach(RF::EntityID id, const RiftAPI::Vec3& spawnPos,
            const MonsterTuning& tun, RiftAPI::API* apiRef,
            RFB::EventBus* busRef = nullptr, uint16_t producer = 0);

        void OnTick(float dt, float nowS);
        void OnDamaged(RF::EntityID instigator, float amount, float nowS);
        void OnHardCC(bool) {}

        uint8_t AiFlags() const;

    private:
        // publish helper (safe if bus==nullptr) — template lives in header
        template <typename PayloadT>
        void publish(uint16_t type, const PayloadT& payload, RFB::Stage stage, uint16_t priority = 100);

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

        // Safe LOS: true if API lacks an LOS hook
        bool hasLOS(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) const;
    };

    // ------- Inline template body (must remain in a header) -------
    template <typename PayloadT>
    inline void MonsterAI::publish(uint16_t type, const PayloadT& payload,
        RFB::Stage stage, uint16_t priority) {
        if (!bus) return;
        bus->publish_t(stage, type, priority, producerId, payload);
    }

} // namespace RiftAI
