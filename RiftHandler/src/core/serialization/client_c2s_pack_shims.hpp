#pragma once
#include <vector>
#include <cstdint>
#include <cstring>

#include "../c2s_messages/c2s_messages.hpp"
#include "rfh_wire_core.hpp"
#include "rfh_wire_endian_and_serializers.hpp"

// Only ToKind + FREE PackBody in this file.
// Do NOT define Wire::Pack here.

namespace RiftHandler::Wire {
    template<class Msg> struct ToKind;

    // ---- C2S kind mapping ----
    template<> struct ToKind<::RiftHandler::C2S::JoinRequestMsg> { static constexpr Kind value = Kind::C2S_JoinRequest; };
    template<> struct ToKind<::RiftHandler::C2S::PingMsg> { static constexpr Kind value = Kind::C2S_Ping; };
    template<> struct ToKind<::RiftHandler::C2S::MovementInputMsg> { static constexpr Kind value = Kind::C2S_MovementInput; };
    template<> struct ToKind<::RiftHandler::C2S::TurnIntentMsg> { static constexpr Kind value = Kind::C2S_TurnIntent; };
    template<> struct ToKind<::RiftHandler::C2S::RiftStepActivationMsg> { static constexpr Kind value = Kind::C2S_RiftStepActivation; };
    template<> struct ToKind<::RiftHandler::C2S::BasicAttackIntentMsg> { static constexpr Kind value = Kind::C2S_BasicAttackIntent; };
    template<> struct ToKind<::RiftHandler::C2S::UseAbilityMsg> { static constexpr Kind value = Kind::C2S_UseAbility; };
    template<> struct ToKind<::RiftHandler::C2S::InteractMsg> { static constexpr Kind value = Kind::C2S_UseInteract; };
} // namespace RiftHandler::Wire

namespace RiftHandler::C2S {

    // JoinRequest — matches server Unpack: ts (u64), raw 36B id, raw 32B username
    inline void PackBody(std::vector<uint8_t>& out, const JoinRequestMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        out.insert(out.end(), m.character_id_to_load, m.character_id_to_load + 36);
        out.insert(out.end(), m.username, m.username + 32);
    }

    // Ping — ts (u64)
    inline void PackBody(std::vector<uint8_t>& out, const PingMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
    }

    // MovementInput — matches server Unpack (three separate bool bytes)
    inline void PackBody(std::vector<uint8_t>& out, const MovementInputMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.input_sequence);
        PackVec3LE(out, m.local_direction_intent);
        PackVec3LE(out, m.aim_direction);

        PackScalarLE(out, static_cast<uint8_t>(m.is_sprinting ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_jumping ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_crouching ? 1 : 0));

        PackScalarLE(out, m.stance); // write with its native width
    }

    // TurnIntent — ts (u64), delta (f32)
    inline void PackBody(std::vector<uint8_t>& out, const TurnIntentMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.turn_delta_degrees);
    }

// RiftStepActivation — ts (u64), intent (enum), flags (u32), [optional hint Vec3]
    inline void PackBody(std::vector<uint8_t>& out, const RiftStepActivationMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);      // u64
        PackEnumLE(out, m.directional_intent);       // <— enum-safe write (matches server UnpackEnumLE)
        PackScalarLE(out, m.flags);                    // u32 (matches server UnpackScalarLE)
        if (m.flags & RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
            PackVec3LE(out, m.client_hint_target);     // 12 bytes
        }
    }

    // BasicAttackIntent — ts (u64), aim Vec3, src EID, tgt EID
    inline void PackBody(std::vector<uint8_t>& out, const BasicAttackIntentMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackVec3LE(out, m.aim_direction);
        PackScalarLE(out, m.source_entity_id);
        PackScalarLE(out, m.target_entity_id);
    }

    // UseAbility — ts (u64), ability_id (u16 or u32 — pack native), target_eid, target_pos
    inline void PackBody(std::vector<uint8_t>& out, const UseAbilityMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        // Pack with native width to match your struct definition
        if constexpr (sizeof(m.ability_id) == 2) {
            PackScalarLE(out, static_cast<uint16_t>(m.ability_id));
        }
        else {
            PackScalarLE(out, static_cast<uint32_t>(m.ability_id));
        }
        PackScalarLE(out, m.target_entity_id);
        PackVec3LE(out, m.target_position);
    }

    // Interact — empty body (server Unpack accepts no fields)
    inline void PackBody(std::vector<uint8_t>& out, const InteractMsg&) {
        (void)out;
    }

} // namespace RiftHandler::C2S
