// RiftHandler/include/c2s_messages/c2s_messages.hpp
#pragma once

#include <cstdint>
#include <string>
#include <array>

#include "include/RiftShared/Math.hpp"
#include "../common_types/common_types.hpp"

namespace RiftHandler::C2S {

    using Shared::EntityId;
    using Shared::AbilityId;

    // =================== Movement (realtime lane) ===================
    struct C2S_MovementInputMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        std::uint32_t input_sequence{ 0 };

        RF::Vec3 local_direction_intent{ 0.f, 0.f, 0.f };
        RF::Vec3 aim_direction{ 0.f, 0.f, 1.f };

        std::uint8_t is_sprinting{ 0 };
        std::uint8_t is_jumping{ 0 };
        std::uint8_t is_crouching{ 0 };
        std::uint8_t stance{ 0 };
    };

    struct C2S_TurnIntentMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        float turn_delta_degrees{ 0.f };
    };

    // =================== RiftStep Activation (realtime lane) ===================
    enum class C2S_RiftStepDirectionalIntent : std::uint8_t {
        Default_Backward = 0,
        Intentional_Forward = 1,
        Intentional_Backward = 2,
        Intentional_Left = 3,
        Intentional_Right = 4
    };

    struct C2S_RiftStepActivationMsg {
        enum : std::uint16_t {
            RSF_HAS_HINT_TARGET = 1u << 0
        };

        std::uint64_t client_timestamp_ms{ 0 };
        C2S_RiftStepDirectionalIntent directional_intent{ C2S_RiftStepDirectionalIntent::Default_Backward };
        std::uint16_t flags{ 0 };
        RF::Vec3 client_hint_target{ 0.f, 0.f, 0.f }; // only if RSF_HAS_HINT_TARGET
    };

    // =================== Combat Intents (realtime lane) ===================
    struct C2S_BasicAttackIntentMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        RF::Vec3 aim_direction{ 0.f, 0.f, 1.f };
        EntityId source_entity_id{ 0 };
        EntityId target_entity_id{ 0 };
    };

    struct C2S_UseAbilityMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        AbilityId ability_id{ 0 };
        EntityId  target_entity_id{ 0 };
        RF::Vec3  target_position{ 0.f, 0.f, 0.f };
    };

    struct C2S_InteractMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        EntityId target_entity_id{ 0 };
        RF::Vec3 target_position{ 0.f, 0.f, 0.f };
    };

    struct C2S_PingMsg {
        std::uint64_t client_timestamp_ms{ 0 };
    };

    // =================== Join / session (semi-realtime lane) ===================
    struct C2S_JoinRequestMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        std::array<char, 36> character_id_to_load{}; // fixed 36 bytes
        std::array<char, 32> username{};             // fixed 32 bytes
    };

    struct C2S_QuitMsg {
        std::uint64_t client_timestamp_ms{ 0 };
    };

    // =================== UI / Inventory (non-realtime lane) ===================
    struct C2S_RequestInventory {
        std::uint64_t client_timestamp_ms{ 0 };
    };

    struct C2S_SwapActiveSet {
        std::uint64_t client_timestamp_ms{ 0 };
        std::uint8_t  loadout_index{ 0xFF };
    };

    // =================== AUTH / VERSIONING (meta lane - variable strings) ===================
    // Strong suggestion: send these over a separate logical channel / different packet kind.
    struct C2S_LoginCredentialsMsg {
        std::string email;
        std::string password;
        std::string channel;
        std::string platform;
        std::string clientVersion;
    };

    struct C2S_RedeemKeyMsg {
        std::string code;
    };

    struct C2S_SessionResumeMsg {
        Shared::SessionGuid16 sessionGuid{};
        std::string channel;
        std::string clientVersion;
    };

    // =================== Chat (meta lane) ===================
    struct C2S_ChatSendMsg {
        std::uint64_t client_timestamp_ms{ 0 };
        Shared::ChatChannel channel{ Shared::ChatChannel::Local };
        std::string text;
        std::string targetName; // whisper target, etc
    };

    // =================== Inventory / Equip (meta lane) ===================
    struct C2S_MoveGridMsg {
        std::uint32_t from{ 0 };
        std::int32_t  to{ 0 };
    };

    struct C2S_EquipArmorMsg {
        std::uint8_t  slot{ 0 };
        std::uint16_t playerLevel{ 1 };
        std::uint64_t iid{ 0 };
    };

    struct C2S_UnequipArmorMsg {
        std::uint8_t  slot{ 0 };
        std::uint8_t  toGridHasValue{ 0 };
        std::uint32_t toGrid{ 0 };
    };

    struct C2S_EquipWeaponMsg {
        std::uint8_t  loadout{ 0 };
        std::uint8_t  set{ 0 };
        std::uint8_t  hand{ 0 };
        std::uint16_t playerLevel{ 1 };
        std::uint64_t iid{ 0 };
    };

    struct C2S_UnequipWeaponMsg {
        std::uint8_t  loadout{ 0 };
        std::uint8_t  set{ 0 };
        std::uint8_t  hand{ 0 };
        std::uint8_t  toGridHasValue{ 0 };
        std::uint32_t toGrid{ 0 };
    };

    struct C2S_ResizeGridMsg {
        std::uint8_t newCap{ 32 };
    };

    struct C2S_SetActiveSetMsg {
        std::uint8_t loadout{ 0 };
        std::uint8_t set{ 0 };
    };

} // namespace RiftHandler::C2S
