#pragma once
#include <cstring>
#include "rfh_wire_endian_and_serializers.hpp"
#include "../c2s_messages/c2s_messages.hpp"

namespace RiftHandler::C2S {

    // MovementInput
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, MovementInputMsg& m) {
        using Wire::UnpackScalarLE; using Wire::UnpackBoolLE; using Wire::UnpackVec3LE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        if (!UnpackScalarLE(d, o, M, m.input_sequence))      return false;
        if (!UnpackVec3LE(d, o, M, m.local_direction_intent)) return false;
        if (!UnpackVec3LE(d, o, M, m.aim_direction))      return false;
        if (!UnpackBoolLE(d, o, M, m.is_sprinting))       return false;
        if (!UnpackBoolLE(d, o, M, m.is_jumping))         return false;
        if (!UnpackBoolLE(d, o, M, m.is_crouching))       return false;
        if (!UnpackScalarLE(d, o, M, m.stance))             return false;
        return true;
    }

    // TurnIntent
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, TurnIntentMsg& m) {
        using Wire::UnpackScalarLE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        if (!UnpackScalarLE(d, o, M, m.turn_delta_degrees))  return false;
        return true;
    }

    // RiftStepActivation
// C2S — RiftStepActivation (new layout: ts, intent, flags, [hint Vec3])
inline bool Unpack(const uint8_t* d, size_t& o, size_t M, RiftStepActivationMsg& m) {
    using Wire::UnpackScalarLE; using Wire::UnpackEnumLE; using Wire::UnpackVec3LE;

    if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
    if (!UnpackEnumLE  (d, o, M, m.directional_intent))  return false;

    // Flags (must be present in the new layout)
    if (!UnpackScalarLE(d, o, M, m.flags)) return false;

    if (m.flags & RSF_HAS_HINT_TARGET) {
        if (!UnpackVec3LE(d, o, M, m.client_hint_target)) return false;
    }
    return true;
}

    // BasicAttackIntent
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, BasicAttackIntentMsg& m) {
        using Wire::UnpackScalarLE; using Wire::UnpackVec3LE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        if (!UnpackVec3LE(d, o, M, m.aim_direction))      return false;
        if (!UnpackScalarLE(d, o, M, m.source_entity_id))   return false;
        if (!UnpackScalarLE(d, o, M, m.target_entity_id))   return false;
        return true;
    }

    // UseAbility
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, UseAbilityMsg& m) {
        using Wire::UnpackScalarLE; using Wire::UnpackVec3LE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        if (!UnpackScalarLE(d, o, M, m.ability_id))         return false; // uint16_t
        if (!UnpackScalarLE(d, o, M, m.target_entity_id))   return false;
        if (!UnpackVec3LE(d, o, M, m.target_position))   return false;
        return true;
    }

    // Ping
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, PingMsg& m) {
        using Wire::UnpackScalarLE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        return true;
    }

    // JoinRequest (fixed 36 + 32)
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, JoinRequestMsg& m) {
        using Wire::UnpackScalarLE;
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;
        if (o + 36 + 32 > M) return false;
        std::memcpy(m.character_id_to_load, d + o, 36); o += 36;
        std::memcpy(m.username, d + o, 32); o += 32;
        return true;
    }

    // InteractMsg — adjust when you finalize its fields.
    // This “no-body” reader is okay if the message has no payload, and still satisfies the template.
    inline bool Unpack(const uint8_t*, size_t&, size_t, InteractMsg&) {
        return true;
    }

} // namespace RiftHandler::C2S
