// File: RiftHandler/include/net/serialization/server_c2s_unpack_shims.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <array>

#include "include/c2s_messages/c2s_messages.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"

namespace RiftHandler::C2S {

    // NOTE:
    // - Your bounded strings in the client pack shims are written via PackStringLE().
    // - Your client S2C unpacks are clearly u16-length-prefixed (Str16).
    // Deterministic choice: treat bounded strings as u16-length-prefixed here as well.

    static inline bool UnpackStringBounded(const uint8_t* d, size_t& off, size_t max,
        std::string& s, size_t maxChars) {
        using ::RiftHandler::Wire::UnpackScalarLE;

        uint16_t n = 0;
        if (!UnpackScalarLE(d, off, max, n)) return false;
        if (n > maxChars) return false;
        if (off + n > max) return false;

        s.assign(reinterpret_cast<const char*>(d + off), static_cast<size_t>(n));
        off += static_cast<size_t>(n);
        return true;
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
            && UnpackScalarLE(d, off, max, m.is_sprinting)   // u8 on wire
            && UnpackScalarLE(d, off, max, m.is_jumping)     // u8 on wire
            && UnpackScalarLE(d, off, max, m.is_crouching)   // u8 on wire
            && UnpackScalarLE(d, off, max, m.stance);        // u8 on wire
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
        if (!UnpackEnumLE(d, off, max, m.directional_intent)) return false; // u8
        if (!UnpackScalarLE(d, off, max, m.flags)) return false;            // u16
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
            && UnpackScalarLE(d, off, max, m.ability_id)       // u32
            && UnpackScalarLE(d, off, max, m.target_entity_id) // u64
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
        return UnpackStringBounded(d, off, max, m.email, 256)
            && UnpackStringBounded(d, off, max, m.password, 512)
            && UnpackStringBounded(d, off, max, m.channel, 64)
            && UnpackStringBounded(d, off, max, m.platform, 64)
            && UnpackStringBounded(d, off, max, m.clientVersion, 64);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_RedeemKeyMsg& m) {
        m = {};
        return UnpackStringBounded(d, off, max, m.code, 64);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_SessionResumeMsg& m) {
        m = {};
        return UnpackFixedU8(d, off, max, m.sessionGuid)
            && UnpackStringBounded(d, off, max, m.channel, 64)
            && UnpackStringBounded(d, off, max, m.clientVersion, 64);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, C2S_ChatSendMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        m = {};
        return UnpackScalarLE(d, off, max, m.client_timestamp_ms)
            && UnpackEnumLE(d, off, max, m.channel)                  // u8
            && UnpackStringBounded(d, off, max, m.text, 256)
            && UnpackStringBounded(d, off, max, m.targetName, 64);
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
