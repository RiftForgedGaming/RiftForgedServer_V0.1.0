// RiftHandler/include/common_types/common_types.hpp
#pragma once
#include <cstdint>
#include <array>

namespace RiftHandler::Shared {

    // ----------------- Canonical wire-friendly ids -----------------
    using EntityId = std::uint64_t;
    using UserId = std::uint64_t;
    using CharId = std::uint64_t;

    using AbilityId = std::uint32_t; // stable id / registry id
    using ItemDefId = std::uint32_t; // stable id / registry id
    using StatusTag = std::uint32_t; // stable id / semantic tag
    using AnimId = std::uint16_t; // animation registry id

    // ----------------- Small data blocks -----------------
    struct AnimState {
        AnimId    current_anim_id{ 0 };
        std::uint16_t blend_state{ 0 };
        float     blend_weight{ 0.0f };
    };

    enum class DamageType : std::uint8_t {
        None = 0,
        Physical,
        Radiant,
        Frost,
        Lightning,
        Necrotic,
        Void,
        Cosmic,
        Poison,
        Nature,
        Aetherial
    };

    enum class StunSeverity : std::uint8_t {
        None = 0,
        Light,
        Medium,
        Heavy,
        Root
    };

    enum class OperationResultCode : std::int16_t {
        Success = 0,
        Error_Generic = -1,
        Error_NotFound = -2,
        Error_PermissionDenied = -3,
        Error_InvalidParameters = -4,
        Error_NotEnoughResources_Will = -10,
        Error_NotEnoughResources_Shimmer = -11,
        Error_CooldownActive = -12
    };

    struct DamageInstance {
        std::int32_t amount{ 0 };
        DamageType   type{ DamageType::None };
        std::uint8_t is_crit{ 0 }; // keep wire simple; pack as u8
    };

    struct StunInstance {
        StunSeverity severity{ StunSeverity::None };
        std::uint32_t duration_ms{ 0 };
    };

    struct BasicItemDescriptor {
        ItemDefId item_definition_id{ 0 };
        std::uint32_t quantity{ 0 };
    };

    // ----------------- Chat -----------------
    enum class ChatChannel : std::uint8_t {
        Local = 0,
        Global = 1,
        Party = 2,
        Whisper = 3,
        Guild = 4,
        System = 5
    };

    struct SenderInfo {
        UserId   userId{ 0 };
        CharId   charId{ 0 };
        EntityId entityId{ 0 };
    };

    // Optional: fixed-size GUID for session resume/login
    using SessionGuid16 = std::array<std::uint8_t, 16>;

} // namespace RiftHandler::Shared
