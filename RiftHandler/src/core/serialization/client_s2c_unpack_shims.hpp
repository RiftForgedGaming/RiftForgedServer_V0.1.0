#pragma once
#include <vector>
#include <cstdint>
#include <string>
#include <type_traits>

#include "../s2c_messages/s2c_messages.hpp"
#include "rfh_wire_endian_and_serializers.hpp" // UnpackScalarLE/Vec/String/Enum

// NOTE:
// These are FREE functions in the *message namespace* so ADL lets
// RiftHandler::Wire::Unpack<Msg>(...) find them automatically.
// Signature expected by rfh_wire_core.hpp is:
//   bool Unpack(const uint8_t* src, size_t& off, size_t len, Msg& m)

namespace RiftHandler::S2C {

    // ---- PONG: uint64 client_ts, uint64 server_ts
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_PongMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        return UnpackScalarLE(src, off, len, m.client_timestamp_ms)
            && UnpackScalarLE(src, off, len, m.server_timestamp_ms);
    }

    // ---- JOIN_SUCCESS: u32 assigned_player_id, u16 tick_rate, string welcome
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_JoinSuccessMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackStringLE;
        return UnpackScalarLE(src, off, len, m.assigned_player_id)
            && UnpackScalarLE(src, off, len, m.server_tick_rate_hz)
            && UnpackStringLE(src, off, len, m.welcome_message);
    }

    // ---- BasicAttackFailed: u32 source/instigator, enum reason
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_BasicAttackFailedMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        uint32_t id{};
        if (!UnpackScalarLE(src, off, len, id)) return false;
        if constexpr (requires { m.source_entity_id = id; }) m.source_entity_id = id;
        else if constexpr (requires { m.instigator_entity_id = id; }) m.instigator_entity_id = id;
        else { return false; }
        return UnpackEnumLE(src, off, len, m.reason);
    }

    // ---- AbilityFailed: u32 instigator/source, u32/16 ability_id, enum reason
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_AbilityFailedMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        uint32_t id{};
        if (!UnpackScalarLE(src, off, len, id)) return false;
        if constexpr (requires { m.instigator_entity_id = id; }) m.instigator_entity_id = id;
        else if constexpr (requires { m.source_entity_id = id; }) m.source_entity_id = id;
        else { return false; }
        if (!UnpackScalarLE(src, off, len, m.ability_id)) return false; // width handled by overloads
        return UnpackEnumLE(src, off, len, m.reason);
    }

    // ---- RiftStepInitiated: id, 3x Vec3, float, 3 strings, 2x arrays<uint32>
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_RiftStepInitiatedMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;
        using ::RiftHandler::Wire::UnpackStringLE;

        if (!UnpackScalarLE(src, off, len, m.instigator_entity_id)) return false;
        if (!UnpackVec3LE(src, off, len, m.actual_start_position)) return false;
        if (!UnpackVec3LE(src, off, len, m.calculated_target_position)) return false;
        if (!UnpackVec3LE(src, off, len, m.actual_final_position)) return false;
        if (!UnpackScalarLE(src, off, len, m.cosmetic_travel_duration_sec)) return false;

        if (!UnpackStringLE(src, off, len, m.start_vfx_id))  return false;
