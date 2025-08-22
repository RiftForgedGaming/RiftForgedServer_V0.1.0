#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <optional>
#include "../common_types/common_types.hpp"

namespace RiftHandler::S2C {

    using Shared::Vec3;
    using Shared::Quaternion;
    using Shared::DamageInstance;
    using Shared::StunInstance;
    using Shared::StatusEffectCategory;
    using Shared::AnimState;

    // Enums
    enum class ResourceType : uint8_t {
        Will = 0,
        Health = 1,
        Shimmer_Notification = 2
    };

    enum class CombatEventType : uint8_t {
        None = 0,
        DamageDealt = 1,
        HealReceived = 2,
        Miss = 3,
        Dodge = 4,
        Block = 5,
        Parry = 6,
        CriticalHit = 7,
        AbilityInterrupt = 8
    };

    enum class BasicAttackFailureReason : uint8_t {
        UNKNOWN = 0,
        ON_COOLDOWN = 1,
        OUT_OF_RANGE = 2,
        INVALID_TARGET = 3,
        NOT_ENOUGH_RESOURCES = 4,
        OBSTRUCTED = 5
    };

    enum class RiftStepFailureReason : uint8_t {
        UNKNOWN = 0,
        ON_COOLDOWN = 1,
        NOT_ENOUGH_RESOURCES = 2,
        OBSTRUCTED = 3,
        INVALID_DESTINATION = 4
    };

    enum class AbilityFailureReason : uint8_t {
        UNKNOWN = 0,
        ON_COOLDOWN = 1,
        NOT_ENOUGH_RESOURCES = 2,
        INVALID_TARGET = 3,
        OUT_OF_RANGE = 4,
        INTERRUPTED = 5,
        CHANNELING_FAILED = 6,
        MISSING_REQUIREMENTS = 7
    };

    // Core Messages

    struct S2C_PongMsg {
        uint64_t client_timestamp_ms;
        uint64_t server_timestamp_ms;
    };

    struct S2C_JoinSuccessMsg {
        uint64_t assigned_player_id;
        uint16_t server_tick_rate_hz;
        std::string welcome_message;
    };

    struct S2C_JoinFailedMsg {
        int16_t reason_code;
        std::string reason_message;
    };

    struct S2C_ResourceUpdateMsg {
        ResourceType resource_type;
        int32_t current_value;
        uint32_t max_value;
    };

    struct S2C_BasicAttackFailedMsg {
        uint64_t player_id;
        BasicAttackFailureReason reason;
        uint64_t instigator_entity_id;
        uint64_t source_entity_id;
    };

    struct S2C_RiftStepFailedMsg {
        uint64_t player_id;
        RiftStepFailureReason reason;
    };

    struct S2C_AbilityFailedMsg {
        std::optional<uint64_t> player_id;
        uint32_t ability_id;
        AbilityFailureReason reason;
        uint64_t instigator_entity_id;
        uint64_t source_entity_id;
    };
    struct S2C_NPCQuestGiverMessage {
        uint64_t player_id;
        uint32_t characeter_level;
        uint64_t npc_id;
        bool prerequisitesMet;
    };
    struct S2C_NPCInteractMessage {
        uint64_t player_id;
		uint64_t npc_id;
        bool interactFailed;
		std::string dialogText;
    };

    struct S2C_EnvironmentInteractMessage {
        uint64_t player_id;
		uint64_t object_id;
		bool interactFailed;
    };

    struct S2C_LootUpdateMessage {
        uint64_t player_id;
        uint64_t loot_id;
        bool isRareLootDrop;
        bool isVaelithDrop;
    };

    struct S2C_TradeUpdateMessage {
        uint64_t player_id;
        uint64_t trade_partner_id;
        bool tradeSuccessful;
        std::string tradeUpdateText;
    };

    struct S2C_QuestUpdateMessage {
        uint64_t player_id;
        uint32_t quest_id;
        bool questCompleted;
        std::string questUpdateText;
	};


    struct CombatEvent_DamageDealtDetails {
        uint64_t source_entity_id;
        uint64_t target_entity_id;
        DamageInstance damage_info;
        bool is_kill;
        bool is_basic_attack;
    };

    struct S2C_EntityStateUpdateMsg {
        uint64_t entity_id;
        Vec3 position;
        Quaternion orientation;
        int32_t current_health;
        uint32_t max_health;
        int32_t current_will;
        uint32_t max_will;
        uint64_t server_timestamp_ms;
        uint32_t animation_state_id;
        std::vector<StatusEffectCategory> active_status_effects;
    };

    struct S2C_RiftStepInitiatedMsg {
        uint64_t instigator_entity_id;
        Vec3 actual_start_position;
        Vec3 calculated_target_position;
        Vec3 actual_final_position;
        float cosmetic_travel_duration_sec;
        std::string start_vfx_id;
        std::string travel_vfx_id;
        std::string end_vfx_id;
        std::vector<uint32_t> entry_effect_ids;
        std::vector<uint32_t> exit_effect_ids;
    };

  /*  struct SnapshotEntity {
        uint64_t entity_id;
        bool is_active;
        Quaternion orientation;
        AnimState anim;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };*/

    struct EntityState {
        uint64_t entity_id;
        Vec3 position;
        bool is_active;
        Quaternion orientation;
        int32_t current_health;
        uint32_t max_health;
        int32_t current_will;
        uint32_t max_will;
        AnimState anim;
        uint32_t animation_state_id;
        bool alive;
        std::vector<StatusEffectCategory> active_status_effects;        
        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct SnapshotMsg {
        uint32_t server_tick;
        std::vector<EntityState> entity_states;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t max_len);
    };

    struct EffectParam {
        uint16_t key;
        float value;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct EffectData {
        uint32_t effect_id;
        std::vector<EffectParam> params;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t& offset, size_t max_len);
    };

    struct EffectMsg {
        std::vector<EffectData> effect_id;
        uint64_t entity_id;
        Vec3 position;
        uint32_t intensity;
        uint32_t server_tick;

        void Pack(std::vector<uint8_t>& out) const;
        bool Unpack(const uint8_t* data, size_t max_len);
    };

} // namespace RiftHandler::S2C
