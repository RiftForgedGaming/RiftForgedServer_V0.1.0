// RiftHandler/include/common_types/common_types.hpp
#pragma once

#include <cstdint>
#include <array>
#include <type_traits>

#include "include/RiftShared/Ids.hpp"

namespace RiftHandler::Shared {

    // ----------------- Canonical ids (must match RiftShared/Ids.hpp) -----------------
    using RF::EntityID;
    using RF::UserID;

    // If CharID is not currently in RiftShared/Ids.hpp, add it there (patch below).
    using RF::CharID;

    using RF::AbilityID;

    // Registry / semantic ids (wire-stable widths)
    using ItemDefId = std::uint32_t;
    using StatusTag = std::uint32_t;
    using AnimId = std::uint16_t;

    // ----------------- Drift guards -----------------
    static_assert(sizeof(EntityID) == 4, "EntityId must remain 32-bit (wire + GPU friendliness).");
    static_assert(std::is_trivially_copyable_v<EntityID>, "EntityId must be trivially copyable.");

    static_assert(sizeof(UserID) == 8, "UserId must remain 64-bit.");
    static_assert(sizeof(CharID) == 8, "CharId must remain 64-bit.");
    static_assert(sizeof(AbilityID) == 4, "AbilityId must remain 32-bit.");

    static_assert(sizeof(ItemDefId) == 4, "ItemDefId must remain 32-bit.");
    static_assert(sizeof(StatusTag) == 4, "StatusTag must remain 32-bit.");
    static_assert(sizeof(AnimId) == 2, "AnimId must remain 16-bit.");

    // ----------------- Small data blocks -----------------
    struct AnimState {
        AnimId       current_anim_id{ 0 };
        std::uint16_t blend_state{ 0 };
        float        blend_weight{ 0.0f };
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
        std::uint8_t is_crit{ 0 };
    };

    struct StunInstance {
        StunSeverity severity{ StunSeverity::None };
        std::uint32_t duration_ms{ 0 };
    };

    struct BasicItemDescriptor {
        ItemDefId     item_definition_id{ 0 };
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
        UserID   userId{ 0 };
        CharID   charId{ 0 };
        EntityID entityId{ 0 };
    };

    using SessionGuid16 = std::array<std::uint8_t, 16>;

} // namespace RiftHandler::Shared
