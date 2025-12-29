// File: RiftHandler/include/net/serialization/server_c2s_unpack_shims.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <array>
#include <utility> 

#include "include/c2s_messages/c2s_messages.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"

namespace RiftHandler::C2S {
    namespace detail {
        template<class T>
        consteval size_t WireIdBytes() {
            if constexpr (requires { std::declval<T&>().v; }) {
                return sizeof(decltype(std::declval<T&>().v));
            }
            else {
                return sizeof(T);
            }
        }
    }
    static_assert(std::is_same_v<std::underlying_type_t<C2S_RiftStepDirectionalIntent>, std::uint8_t>,
        "Wire expects C2S_RiftStepDirectionalIntent to be u8.");

    static_assert(std::is_same_v<std::underlying_type_t<Shared::ChatChannel>, std::uint8_t>,
        "Wire expects Shared::ChatChannel to be u8.");

    static_assert(sizeof(Shared::SessionGuid16) == 16,
        "Wire expects SessionGuid16 to be exactly 16 bytes.");

    // If your protocol design expects these fixed widths (your comments imply it does):
    static_assert(sizeof(EntityID) == 4, "Wire expects EntityId to be exactly 32-bit.");

    static_assert(
        // Struct wrapper with .v (your RF::EntityID case)
        (requires { std::declval<EntityID&>().v; } &&
            sizeof(std::remove_reference_t<decltype(std::declval<EntityID&>().v)>) == 4) ||
        // Or plain integral id
        (std::is_integral_v<EntityID> && sizeof(EntityID) == 4),
        "Wire expects EntityId to carry a 32-bit value (EntityId::v or integral)."
        );

    static_assert(sizeof(AbilityID) == 4, "Wire expects AbilityId to be 32-bit.");
    // -------------------------------------------------------------------------
    // Limits (must match client_c2s_pack_shims.hpp)
    // -------------------------------------------------------------------------
    static constexpr std::size_t kMaxEmailChars = 256;
    static constexpr std::size_t kMaxPasswordChars = 512;
    static constexpr std::size_t kMaxChannelChars = 64;
    static constexpr std::size_t kMaxPlatformChars = 64;
    static constexpr std::size_t kMaxClientVersionChars = 64;
    static constexpr std::size_t kMaxRedeemCodeChars = 64;
    static constexpr std::size_t kMaxChatTextChars = 256;
    static constexpr std::size_t kMaxTargetNameChars = 64;

    static inline bool UnpackStringBounded(const uint8_t* d, size_t& off, size_t max,
        std::string& s, size_t maxChars)
    {
        // Hard requirement: must match PackStringLE.
        if (!::RiftHandler::Wire::UnpackStringLE(d, off, max, s)) return false;
        return s.size() <= maxChars;
    }

    template<size_t N>
    static inline bool UnpackFixed(const uint8_t* d, size_t& off, size_t max, std::array<char, N>& out) {
        if (off + N > max) return false;
        std::memcpy(out.data(), d + off, N);
        off += N;
        return true;
    }

    template<size_t N>
    static inline bool UnpackFixedU8(const uint8_t* d, size_t& off, size_t max, std::array<uint8_t, N>& out) {
        if (off + N > max) return false;
        std::memcpy(out.data(), d + off, N);
        off += N;
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_MovementInputMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackScalarLE(d, off, max, m.input_sequence)
            && UnpackVec3LE(d, off, max, m.local_direction_intent)
            && UnpackVec3LE(d, off, max, m.aim_direction)
            && UnpackScalarLE(d, off, max, m.is_sprinting)
            && UnpackScalarLE(d, off, max, m.is_jumping)
            && UnpackScalarLE(d, off, max, m.is_crouching)
            && UnpackScalarLE(d, off, max, m.stance);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_TurnIntentMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackScalarLE(d, off, max, m.turn_delta_degrees);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_RiftStepActivationMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        using ::RiftHandler::Wire::UnpackVec3LE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.client_timestamp_ms)) return false;
        if (!UnpackEnumLE(d, off, max, m.directional_intent)) return false;
        if (!UnpackScalarLE(d, off, max, m.flags)) return false;
        if (m.flags & C2S_RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
            if (!UnpackVec3LE(d, off, max, m.client_hint_target)) return false;
        }
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_BasicAttackIntentMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackVec3LE(d, off, max, m.aim_direction)
            && UnpackScalarLE(d, off, max, m.source_entity_id)
            && UnpackScalarLE(d, off, max, m.target_entity_id);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_UseAbilityMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackScalarLE(d, off, max, m.ability_id)
            && UnpackScalarLE(d, off, max, m.target_entity_id)
            && UnpackVec3LE(d, off, max, m.target_position);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_InteractMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackScalarLE(d, off, max, m.target_entity_id)
            && UnpackVec3LE(d, off, max, m.target_position);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_PingMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_JoinRequestMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackFixed(d, off, max, m.character_id_to_load)
            && UnpackFixed(d, off, max, m.username);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_QuitMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_RequestInventory& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_SwapActiveSet& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackScalarLE(d, off, max, m.loadout_index);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_LoginCredentialsMsg& m) {
        m = {};
        return UnpackStringBounded(d, off, max, m.email, kMaxEmailChars)
            && UnpackStringBounded(d, off, max, m.password, kMaxPasswordChars)
            && UnpackStringBounded(d, off, max, m.channel, kMaxChannelChars)
            && UnpackStringBounded(d, off, max, m.platform, kMaxPlatformChars)
            && UnpackStringBounded(d, off, max, m.clientVersion, kMaxClientVersionChars);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_RedeemKeyMsg& m) {
        m = {};
        return UnpackStringBounded(d, off, max, m.code, kMaxRedeemCodeChars);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_SessionResumeMsg& m) {
        m = {};
        return UnpackFixedU8(d, off, max, m.sessionGuid)
            && UnpackStringBounded(d, off, max, m.channel, kMaxChannelChars)
            && UnpackStringBounded(d, off, max, m.clientVersion, kMaxClientVersionChars);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_ChatSendMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackEnumLE(d, off, max, m.channel)
            && UnpackStringBounded(d, off, max, m.text, kMaxChatTextChars)
            && UnpackStringBounded(d, off, max, m.targetName, kMaxTargetNameChars);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_MoveGridMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.from)
            && UnpackScalarLE(d, off, max, m.to);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_EquipArmorMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.slot)
            && UnpackScalarLE(d, off, max, m.playerLevel)
            && UnpackScalarLE(d, off, max, m.iid);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_UnequipArmorMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.slot)
            && UnpackScalarLE(d, off, max, m.toGridHasValue)
            && UnpackScalarLE(d, off, max, m.toGrid);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_EquipWeaponMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.loadout)
            && UnpackScalarLE(d, off, max, m.set)
            && UnpackScalarLE(d, off, max, m.hand)
            && UnpackScalarLE(d, off, max, m.playerLevel)
            && UnpackScalarLE(d, off, max, m.iid);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_UnequipWeaponMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.loadout)
            && UnpackScalarLE(d, off, max, m.set)
            && UnpackScalarLE(d, off, max, m.hand)
            && UnpackScalarLE(d, off, max, m.toGridHasValue)
            && UnpackScalarLE(d, off, max, m.toGrid);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_ResizeGridMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.newCap);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_SetActiveSetMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.loadout)
            && UnpackScalarLE(d, off, max, m.set);
    }

} // namespace RiftHandler::C2S
