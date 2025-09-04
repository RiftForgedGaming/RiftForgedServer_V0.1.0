#pragma once
#include <cstdint>
#include <vector>
#include <optional>
#include "../common_types/common_types.hpp"

namespace RiftHandler::S2C {

    using Shared::DamageInstance;
    using Shared::StunInstance;
    using Shared::AnimState;

    // ---------- Quantized net types (boundary only) ----------
    struct QPos3 { int32_t x, y, z; };       // world centimeters
    struct QQuat { int16_t x, y, z, w; };    // normalized quaternion * 32767
    using EntityId = uint64_t;

    // ---------- Enums ----------
    enum class ResourceType : uint8_t { Will = 0, Health = 1, Shimmer_Notification = 2 };

    enum class CombatEventType : uint8_t {
        None = 0, DamageDealt = 1, HealReceived = 2, Miss = 3, Dodge = 4, Block = 5, Parry = 6, CriticalHit = 7, AbilityInterrupt = 8
    };

    enum class ActionKind : uint8_t { BasicAttack = 0, Ability = 1, RiftStep = 2 };

    enum class FailReason : uint8_t {
        UNKNOWN = 0, ON_COOLDOWN = 1, OUT_OF_RANGE = 2, INVALID_TARGET = 3, NOT_ENOUGH_RESOURCES = 4,
        OBSTRUCTED = 5, INTERRUPTED = 6, CHANNELING_FAILED = 7, MISSING_REQUIREMENTS = 8, INVALID_DESTINATION = 9
    };

    enum class RiftStepEffectKind : uint8_t {
        ApplyStatus = 0, DamagePulse = 1, Knockback = 2, SpawnVFX = 3, PlaySFX = 4, Custom = 255
    };

    // ---------- Core / handshake ----------
    struct S2C_Pong {
        uint32_t server_tick;       // authoritative timebase
        uint32_t echo_client_seq;   // for RTT calc
    };

    struct S2C_JoinSuccess {
        uint64_t player_id;
        uint16_t tick_hz;
        uint16_t proto_version;
        uint32_t motd_tag;          // client maps -> localized string
    };

    struct S2C_JoinFailed {
        int16_t reason_code;
        uint32_t reason_tag;        // string tag instead of text
    };

    // ---------- Resources ----------
    struct S2C_ResourceUpdate {
        ResourceType type;
        uint32_t current_value;
        uint32_t max_value;
    };

    // ---------- Actions: accept / fail (prediction-friendly) ----------
    struct S2C_ActionAccepted {
        uint32_t server_tick;
        uint32_t client_seq;   // echoes request
        ActionKind kind;
        uint32_t   action_id;  // ability_id or attack_slot
    };

    struct S2C_ActionFailed {
        uint32_t server_tick;
        uint32_t client_seq;
        ActionKind kind;
        uint32_t   action_id;
        FailReason reason;
    };

    // ---------- Status / combat (keep small & semantic) ----------
    struct CombatEvent_DamageDealtDetails {
        EntityId source_entity_id;
        EntityId target_entity_id;
        DamageInstance damage_info;
        bool is_kill;
        bool is_basic_attack;
    };

    // ---------- Effects (params are generic k/v, no strings) ----------
    struct EffectParam {
        uint16_t key;
        float    value;
        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct RiftStepEffectPayload {
        RiftStepEffectKind       kind{ RiftStepEffectKind::Custom };
        uint32_t                 effect_tag{ 0 };   // table-driven semantic ID
        uint8_t                  lod{ 0 };          // 0..3 presentation LOD hint
        std::vector<EffectParam> params;
    };

    // ---------- Snapshots (single path for entity state) ----------
    struct EntityState {
        EntityId id;
        QPos3    pos;
        QQuat    rot;
        uint16_t current_health;
        uint16_t max_health;
        uint16_t current_will;
        uint16_t max_will;
        AnimState anim;
        uint64_t status_bits;      // replaces vector<StatusEffectCategory>
        uint8_t  flags;            // bits: active/alive/hidden/etc.

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct SnapshotMsg {
        uint32_t server_tick;
        std::vector<EntityState> entity_states;
        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t max_len);
    };

    // ---------- RiftStep (authoritative + tiny presentation hints) ----------
    struct S2C_RiftStep {
        uint32_t server_tick;
        EntityId instigator_entity_id{ 0 };
        QPos3    actual_start_position{};
        QPos3    calculated_target_position{};
        QPos3    actual_final_position{};
        uint16_t cosmetic_travel_ms{ 250 };

        uint32_t vfx_start_tag{ 0 };
        uint32_t vfx_travel_tag{ 0 };
        uint32_t vfx_end_tag{ 0 };

        std::vector<RiftStepEffectPayload> entry_effects;
        std::vector<RiftStepEffectPayload> exit_effects;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t max_len);
    };

    // ---------- Generic effect/audio spawn ----------
    struct EffectData {
        uint32_t effect_tag;     // semantic (e.g., SOLAR_SLASH)
        uint8_t  variant{ 0 };     // cosmetic variant index
        uint8_t  lod{ 0 };         // 0..3
        std::vector<EffectParam> params;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct S2C_SpawnEffect {
        uint32_t server_tick;
        EntityId source_entity_id{ 0 };   // 0 if none
        EntityId target_entity_id{ 0 };   // 0 if AoE
        QPos3    position{};
        int16_t  dir_x{ 0 }, dir_y{ 0 }, dir_z{ 0 }; // optional; 0 means absent if masked
        uint16_t lifespan_ms{ 0 };
        uint16_t flags{ 0 };              // bits: play_sfx | decal | camera_shake | ...
        std::vector<EffectData> effects;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t max_len);
    };

    // ---------- NPC / Interact / Quest / Trade (UI lane; no strings) ----------
    struct S2C_NPCQuestGiver {
        uint64_t player_id;
        uint32_t character_level;
        uint64_t npc_id;
        bool     prerequisites_met;
    };

    struct S2C_NPCInteract {
        uint64_t player_id;
        uint64_t npc_id;
        bool     interact_failed;
        uint32_t dialog_tag;        // client maps -> localized text
    };

    struct S2C_EnvironmentInteract {
        uint64_t player_id;
        uint64_t object_id;
        bool     interact_failed;
    };

    struct S2C_LootUpdate {
        uint64_t player_id;
        uint64_t loot_id;
        bool     is_rare;
        bool     is_vaelith_drop;
    };

    struct S2C_TradeUpdate {
        uint64_t player_id;
        uint64_t trade_partner_id;
        bool     trade_successful;
        uint32_t trade_update_tag;  // client text tag
    };

    struct S2C_QuestUpdate {
        uint64_t player_id;
        uint32_t quest_id;
        bool     quest_completed;
        uint32_t quest_update_tag;  // client text tag
    };

} // namespace RiftHandler::S2C
