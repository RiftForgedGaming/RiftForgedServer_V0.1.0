#pragma once
#include <cstring>
#include "include/RiftShared/Ids.hpp"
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

    // C2S — RiftStepActivation (tolerant: legacy 8B, ts+intent, or ts+intent+flags[+hint])
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, RiftStepActivationMsg& m) {
        using Wire::UnpackScalarLE; using Wire::UnpackVec3LE;

        // defaults
        m.directional_intent = RiftStepDirectionalIntent::Default_Backward;
        m.flags = 0;
        m.client_hint_target = {};

        // ts (always)
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;

        // legacy: only ts present
        if (o >= M) return true;

        // intent (read as u8 explicitly to avoid enum-size mismatches)
        uint8_t intentU8 = 0;
        if (!UnpackScalarLE(d, o, M, intentU8)) return false;
        m.directional_intent = static_cast<RiftStepDirectionalIntent>(intentU8);

        // if no room for flags, accept packet (ts+intent)
        if (o + sizeof(uint32_t) > M) return true;

        // flags (u32)
        if (!UnpackScalarLE(d, o, M, m.flags)) return false;

        // optional hint
        if (m.flags & RiftHandler::C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
            if (o + 12 > M) {          // not enough bytes -> drop the flag and accept
                m.flags &= ~RiftHandler::C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET;
                return true;
            }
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
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, ChatSendMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        m = {};
        if (!UnpackScalarLE(d, o, M, m.client_timestamp_ms)) return false;

        // channel (u8)
        uint8_t ch = 0;
        if (!UnpackScalarLE(d, o, M, ch)) return false;
        m.channel = static_cast<RiftHandler::Shared::ChatChannel>(ch);

        // text (u16 length + bytes)
        uint16_t tlen = 0;
        if (!UnpackScalarLE(d, o, M, tlen)) return false;
        if (o + tlen > M) return false;
        m.text.assign(reinterpret_cast<const char*>(d + o), tlen); o += tlen;

        // targetName
        uint16_t nlen = 0;
        if (!UnpackScalarLE(d, o, M, nlen)) return false;
        if (o + nlen > M) return false;
        m.targetName.assign(reinterpret_cast<const char*>(d + o), nlen); o += nlen;

        return true;
    }
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, MoveGridMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.from)
            && UnpackScalarLE(d, o, M, m.to);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, EquipArmorMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.slot)
            && UnpackScalarLE(d, o, M, m.playerLevel)
            && UnpackScalarLE(d, o, M, m.iid);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, UnequipArmorMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.slot)
            && UnpackScalarLE(d, o, M, m.toGridHasValue)
            && UnpackScalarLE(d, o, M, m.toGrid);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, EquipWeaponMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.loadout)
            && UnpackScalarLE(d, o, M, m.set)
            && UnpackScalarLE(d, o, M, m.hand)
            && UnpackScalarLE(d, o, M, m.playerLevel)
            && UnpackScalarLE(d, o, M, m.iid);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, UnequipWeaponMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.loadout)
            && UnpackScalarLE(d, o, M, m.set)
            && UnpackScalarLE(d, o, M, m.hand)
            && UnpackScalarLE(d, o, M, m.toGridHasValue)
            && UnpackScalarLE(d, o, M, m.toGrid);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, ResizeGridMsg& m) {
        return ::RiftHandler::Wire::UnpackScalarLE(d, o, M, m.newCap);
    }

    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, SetActiveSetMsg& m) {
        using Wire::UnpackScalarLE;
        return UnpackScalarLE(d, o, M, m.loadout)
            && UnpackScalarLE(d, o, M, m.set);
    }

} // namespace RiftHandler::C2S
