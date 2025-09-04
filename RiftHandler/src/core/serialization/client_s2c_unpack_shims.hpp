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
        uint64_t id{};                         // was u32
        if (!UnpackScalarLE(src, off, len, id)) return false;
        if constexpr (requires { m.source_entity_id = id; })     m.source_entity_id = id;
        else if constexpr (requires { m.instigator_entity_id = id; }) m.instigator_entity_id = id;
        else return false;
        return UnpackEnumLE(src, off, len, m.reason);
    }

    // ---- AbilityFailed: u32 instigator/source, u32/16 ability_id, enum reason
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_AbilityFailedMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        uint64_t id{};                         // was u32
        if (!UnpackScalarLE(src, off, len, id))         return false;
        if constexpr (requires { m.instigator_entity_id = id; }) m.instigator_entity_id = id;
        else if constexpr (requires { m.source_entity_id = id; }) m.source_entity_id = id;
        else return false;
        if (!UnpackScalarLE(src, off, len, m.ability_id)) return false; // width via overload
        return UnpackEnumLE(src, off, len, m.reason);
    }

    // ---- RiftStepInitiated: id, 3x Vec3, float, 3 strings, 2x arrays<uint32>
    inline bool UnpackBody(const uint8_t* p, size_t n, S2C_RiftStepInitiatedMsg& m, size_t& off) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;
        using ::RiftHandler::Wire::UnpackStringLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        auto unpackVecOfEffects = [&](std::vector<RiftStepEffectPayload>& dst)->bool {
            uint32_t cnt = 0; if (!UnpackScalarLE(p, n, off, cnt)) return false;
            dst.resize(cnt);
            for (uint32_t i = 0; i < cnt; ++i) {
                if (!UnpackEnumLE(p, n, off, dst[i].kind)) return false;
                if (!UnpackScalarLE(p, n, off, dst[i].effect_id)) return false;
                uint32_t pc = 0; if (!UnpackScalarLE(p, n, off, pc)) return false;
                dst[i].params.resize(pc);
                for (uint32_t j = 0; j < pc; ++j) {
                    if (!UnpackScalarLE(p, n, off, dst[i].params[j].key))   return false;
                    if (!UnpackScalarLE(p, n, off, dst[i].params[j].value)) return false;
                }
            }
            return true;
            };

        if (!UnpackScalarLE(p, n, off, m.instigator_entity_id))   return false;
        if (!UnpackVec3LE(p, n, off, m.actual_start_position))  return false;
        if (!UnpackVec3LE(p, n, off, m.calculated_target_position)) return false;
        if (!UnpackVec3LE(p, n, off, m.actual_final_position))  return false;
        if (!UnpackScalarLE(p, n, off, m.cosmetic_travel_duration_sec)) return false;
        if (!unpackVecOfEffects(m.entry_effects))              return false;
        if (!unpackVecOfEffects(m.exit_effects))               return false;
        if (!UnpackStringLE(p, n, off, m.start_vfx_id))           return false;
        if (!UnpackStringLE(p, n, off, m.travel_vfx_id))          return false;
        if (!UnpackStringLE(p, n, off, m.end_vfx_id))             return false;
        return true;
    }
    static inline bool UnpackEffect(const uint8_t* s, size_t& off, size_t len, RiftStepEffectPayload& e) {
        using ::RiftHandler::Wire::UnpackEnumLE;
        using ::RiftHandler::Wire::UnpackScalarLE;
        if (!UnpackEnumLE(s, off, len, e.kind))      return false;
        if (!UnpackScalarLE(s, off, len, e.effect_id)) return false;

        uint32_t pc = 0;
        if (!UnpackScalarLE(s, off, len, pc)) return false;
        e.params.resize(pc);
        for (uint32_t i = 0; i < pc; ++i) {
            if (!UnpackScalarLE(s, off, len, e.params[i].key))   return false; // u16
            if (!UnpackScalarLE(s, off, len, e.params[i].value)) return false; // f32
        }
        return true;
    }

    // ---- RiftStepInitiated: u64, 3*Vec3, f32, vec<effects>, vec<effects>, 3*string
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_RiftStepInitiatedMsg& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackVec3LE;
        using ::RiftHandler::Wire::UnpackStringLE;

        if (!UnpackScalarLE(src, off, len, m.instigator_entity_id))      return false; // u64
        if (!UnpackVec3LE(src, off, len, m.actual_start_position))     return false;
        if (!UnpackVec3LE(src, off, len, m.calculated_target_position))return false;
        if (!UnpackVec3LE(src, off, len, m.actual_final_position))     return false;
        if (!UnpackScalarLE(src, off, len, m.cosmetic_travel_duration_sec)) return false;

        // entry_effects
        {
            uint32_t ec = 0;
            if (!UnpackScalarLE(src, off, len, ec)) return false;
            m.entry_effects.resize(ec);
            for (uint32_t i = 0; i < ec; ++i) {
                if (!UnpackEffect(src, off, len, m.entry_effects[i])) return false;
            }
        }
        // exit_effects
        {
            uint32_t ec = 0;
            if (!UnpackScalarLE(src, off, len, ec)) return false;
            m.exit_effects.resize(ec);
            for (uint32_t i = 0; i < ec; ++i) {
                if (!UnpackEffect(src, off, len, m.exit_effects[i])) return false;
            }
        }

        if (!UnpackStringLE(src, off, len, m.start_vfx_id))  return false;
        if (!UnpackStringLE(src, off, len, m.travel_vfx_id)) return false;
        if (!UnpackStringLE(src, off, len, m.end_vfx_id))    return false;
        return true;
    }
}

