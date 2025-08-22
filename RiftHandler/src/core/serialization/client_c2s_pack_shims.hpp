#pragma once
#include <vector>
#include <cstdint>
#include <cstring>

#include "../c2s_messages/c2s_messages.hpp"
#include "rfh_wire_endian_and_serializers.hpp"  // PackScalarLE, PackVec3LE
#include "rfh_wire_core.hpp"                    // Kind

namespace RiftHandler::Wire {
    // Map C2S message → Wire::Kind (adjust names if your enum differs)
    template<> struct ToKind<::RiftHandler::C2S::JoinRequestMsg> { static constexpr Kind value = Kind::C2S_JoinRequest; };
    template<> struct ToKind<::RiftHandler::C2S::PingMsg> { static constexpr Kind value = Kind::C2S_Ping; };
    template<> struct ToKind<::RiftHandler::C2S::MovementInputMsg> { static constexpr Kind value = Kind::C2S_MovementInput; };
    template<> struct ToKind<::RiftHandler::C2S::TurnIntentMsg> { static constexpr Kind value = Kind::C2S_TurnIntent; };
    template<> struct ToKind<::RiftHandler::C2S::RiftStepActivationMsg> { static constexpr Kind value = Kind::C2S_RiftStepActivation; };
} // namespace RiftHandler::Wire

// FREE body packers must live in the message namespace so ADL can find them
namespace RiftHandler::C2S {

    inline void PackBody(std::vector<uint8_t>& out, const JoinRequestMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);                                     // u64
        out.insert(out.end(), m.character_id_to_load, m.character_id_to_load + sizeof(m.character_id_to_load)); // fixed bytes
        out.insert(out.end(), m.username, m.username + sizeof(m.username));                         // fixed bytes
    }

    inline void PackBody(std::vector<uint8_t>& out, const PingMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);                                     // u64
    }

    inline void PackBody(std::vector<uint8_t>& out, const MovementInputMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;
        PackScalarLE(out, m.client_timestamp_ms);                                     // u64
        PackScalarLE(out, m.input_sequence);                                          // u32
        PackVec3LE(out, m.local_direction_intent);                                    // 3*float
        PackVec3LE(out, m.aim_direction);                                             // 3*float
        PackScalarLE(out, static_cast<uint8_t>(m.is_sprinting ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_jumping ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_crouching ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.stance));                            // u8
    }

    inline void PackBody(std::vector<uint8_t>& out, const TurnIntentMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);                                     // u64
        PackScalarLE(out, m.turn_delta_degrees);                                      // float
    }

    inline void PackBody(std::vector<uint8_t>& out, const RiftStepActivationMsg& m) {
        using ::RiftHandler::Wire::PackVec3LE;
        PackVec3LE(out, m.target_position);                                           // 3*float
    }

} // namespace RiftHandler::C2S
