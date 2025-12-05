#pragma once
#include <vector>
#include <cstdint>
#include <type_traits>
#include "include/RiftShared/Ids.hpp"
#include "../s2c_messages/s2c_messages.hpp"
#include "rfh_wire_endian_and_serializers.hpp" // UnpackScalarLE / UnpackEnumLE

// ADL-targeted FREE functions in RiftHandler::S2C:
//   bool Unpack(const uint8_t* src, size_t& off, size_t len, Msg& m)

namespace RiftHandler::S2C {

    // ----- small helpers -----
    template<class E>
    static inline bool UnpackEnumLE(const uint8_t* src, size_t& off, size_t len, E& e) {
        return ::RiftHandler::Wire::UnpackEnumLE(src, off, len, e);
    }
    static inline bool UnpackU32(const uint8_t* src, size_t& off, size_t len, uint32_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }
    static inline bool UnpackU16(const uint8_t* src, size_t& off, size_t len, uint16_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }
    static inline bool UnpackU64(const uint8_t* src, size_t& off, size_t len, uint64_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }
    static inline bool UnpackI32(const uint8_t* src, size_t& off, size_t len, int32_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }
    static inline bool UnpackI16(const uint8_t* src, size_t& off, size_t len, int16_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }
    static inline bool UnpackU8(const uint8_t* src, size_t& off, size_t len, uint8_t& v) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, v);
    }

    static inline bool UnpackQPos3(const uint8_t* src, size_t& off, size_t len, QPos3& p) {
        return UnpackI32(src, off, len, p.x)
            && UnpackI32(src, off, len, p.y)
            && UnpackI32(src, off, len, p.z);
    }

    static inline bool UnpackQQuat(const uint8_t* src, size_t& off, size_t len, QQuat& q) {
        return UnpackI16(src, off, len, q.x)
            && UnpackI16(src, off, len, q.y)
            && UnpackI16(src, off, len, q.z)
            && UnpackI16(src, off, len, q.w);
    }

    // ----- PONG -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_Pong& m) {
        return UnpackU32(src, off, len, m.server_tick)
            && UnpackU32(src, off, len, m.echo_client_seq);
    }

    // ----- JOIN SUCCESS / FAILED -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_JoinSuccess& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU16(src, off, len, m.tick_hz)
            && UnpackU16(src, off, len, m.proto_version)
            && UnpackU32(src, off, len, m.motd_tag);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_JoinFailed& m) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, m.reason_code) // int16_t
            && UnpackU32(src, off, len, m.reason_tag);
    }

    // ----- RESOURCE UPDATE -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_ResourceUpdate& m) {
        return UnpackEnumLE(src, off, len, m.type)
            && UnpackU32(src, off, len, m.current_value)
            && UnpackU32(src, off, len, m.max_value);
    }

    // ----- ACTION ACCEPTED / FAILED -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_ActionAccepted& m) {
        return UnpackU32(src, off, len, m.server_tick)
            && UnpackU32(src, off, len, m.client_seq)
            && UnpackEnumLE(src, off, len, m.kind)
            && UnpackU32(src, off, len, m.action_id);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_ActionFailed& m) {
        return UnpackU32(src, off, len, m.server_tick)
            && UnpackU32(src, off, len, m.client_seq)
            && UnpackEnumLE(src, off, len, m.kind)
            && UnpackU32(src, off, len, m.action_id)
            && UnpackEnumLE(src, off, len, m.reason);
    }

    // ----- ENTITY STATE (use the struct's member Unpack) -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, EntityState& e) {
        return e.Unpack(src, off, len);
    }

    // ----- SNAPSHOT -----
    // If your SnapshotMsg already has a member Unpack(data,max_len) that parses the whole body,
    // we can just forward and consume the remainder.
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, SnapshotMsg& m) {
        const uint8_t* ptr = src + off;
        const size_t   remaining = len - off;
        if (!m.Unpack(ptr, remaining)) return false;
        off = len; // member Unpack consumed the message body
        return true;
    }

    // ----- EFFECT PARAM / PAYLOAD HELPERS -----
    static inline bool UnpackEffectParamVec(const uint8_t* src, size_t& off, size_t len,
        std::vector<EffectParam>& out) {
        uint32_t cnt = 0;
        if (!UnpackU32(src, off, len, cnt)) return false;
        out.resize(cnt);
        for (uint32_t i = 0; i < cnt; ++i) {
            if (!out[i].Unpack(src, off, len)) return false;
        }
        return true;
    }

    static inline bool Unpack(RiftStepEffectPayload& dst, const uint8_t* src, size_t& off, size_t len) {
        if (!UnpackEnumLE(src, off, len, dst.kind)) return false;
        if (!UnpackU32(src, off, len, dst.effect_tag)) return false;
        if (!UnpackU8(src, off, len, dst.lod)) return false;
        return UnpackEffectParamVec(src, off, len, dst.params);
    }

    // ----- S2C_RiftStep (quantized) -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_RiftStep& m) {
        if (!UnpackU32(src, off, len, m.server_tick))             return false;
        if (!UnpackU64(src, off, len, m.instigator_entity_id))    return false;
        if (!UnpackQPos3(src, off, len, m.actual_start_position)) return false;
        if (!UnpackQPos3(src, off, len, m.calculated_target_position)) return false;
        if (!UnpackQPos3(src, off, len, m.actual_final_position)) return false;
        if (!UnpackU16(src, off, len, m.cosmetic_travel_ms))      return false;

        if (!UnpackU32(src, off, len, m.vfx_start_tag))           return false;
        if (!UnpackU32(src, off, len, m.vfx_travel_tag))          return false;
        if (!UnpackU32(src, off, len, m.vfx_end_tag))             return false;

        // entry_effects
        {
            uint32_t ec = 0; if (!UnpackU32(src, off, len, ec)) return false;
            m.entry_effects.resize(ec);
            for (uint32_t i = 0; i < ec; ++i) {
                if (!Unpack(m.entry_effects[i], src, off, len)) return false;
            }
        }
        // exit_effects
        {
            uint32_t ec = 0; if (!UnpackU32(src, off, len, ec)) return false;
            m.exit_effects.resize(ec);
            for (uint32_t i = 0; i < ec; ++i) {
                if (!Unpack(m.exit_effects[i], src, off, len)) return false;
            }
        }
        return true;
    }

    // ----- Generic effect/audio spawn -----
    static inline bool Unpack(const uint8_t* src, size_t& off, size_t len, EffectData& m) {
        if (!UnpackU32(src, off, len, m.effect_tag)) return false;
        if (!UnpackU8(src, off, len, m.variant))    return false;
        if (!UnpackU8(src, off, len, m.lod))        return false;
        return UnpackEffectParamVec(src, off, len, m.params);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_SpawnEffect& m) {
        if (!UnpackU32(src, off, len, m.server_tick))       return false;
        if (!UnpackU64(src, off, len, m.source_entity_id))  return false;
        if (!UnpackU64(src, off, len, m.target_entity_id))  return false;
        if (!UnpackQPos3(src, off, len, m.position))        return false;
        if (!UnpackI16(src, off, len, m.dir_x))             return false;
        if (!UnpackI16(src, off, len, m.dir_y))             return false;
        if (!UnpackI16(src, off, len, m.dir_z))             return false;
        if (!UnpackU16(src, off, len, m.lifespan_ms))       return false;
        if (!UnpackU16(src, off, len, m.flags))             return false;

        uint32_t ec = 0; if (!UnpackU32(src, off, len, ec)) return false;
        m.effects.resize(ec);
        for (uint32_t i = 0; i < ec; ++i) {
            if (!Unpack(src, off, len, m.effects[i])) return false;
        }
        return true;
    }

    // ----- (Optional) NPC / Interact / Quest / Trade -----
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_NPCQuestGiver& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU32(src, off, len, m.character_level)
            && UnpackU64(src, off, len, m.npc_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.prerequisites_met);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_NPCInteract& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU64(src, off, len, m.npc_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.interact_failed)
            && UnpackU32(src, off, len, m.dialog_tag);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_EnvironmentInteract& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU64(src, off, len, m.object_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.interact_failed);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_LootUpdate& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU64(src, off, len, m.loot_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.is_rare)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.is_vaelith_drop);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_TradeUpdate& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU64(src, off, len, m.trade_partner_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.trade_successful)
            && UnpackU32(src, off, len, m.trade_update_tag);
    }

    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_QuestUpdate& m) {
        return UnpackU64(src, off, len, m.player_id)
            && UnpackU32(src, off, len, m.quest_id)
            && ::RiftHandler::Wire::UnpackBoolLE(src, off, len, m.quest_completed)
            && UnpackU32(src, off, len, m.quest_update_tag);
    }

    inline void PackStr16(std::vector<uint8_t>& out, const std::string& s) {
        using ::RiftHandler::Wire::PackScalarLE;
        const auto n = static_cast<uint16_t>(std::min<size_t>(s.size(), 0xFFFF));
        PackScalarLE(out, n);
        out.insert(out.end(), s.data(), s.data() + n);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_ChatMessage& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;

        const size_t kMaxText = 256;
        std::string text = m.text.size() > kMaxText ? m.text.substr(0, kMaxText) : m.text;

        PackScalarLE(out, m.server_tick);         // u32
        PackEnumLE(out, m.channel);               // u8
        PackScalarLE(out, m.from_user);           // u64
        PackScalarLE(out, m.from_char);           // u64
        PackScalarLE(out, m.from_entity);         // u64
        PackScalarLE(out, m.to_user);             // u64
        PackScalarLE(out, m.to_char);             // u64
        PackStr16(out, text);
        PackScalarLE(out, m.flags);               // u8
    }
    inline bool Unpack(const uint8_t* d, size_t& o, size_t M, S2C_NameplateUpdate& m) {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, o, M, m.entity_id)) return false;

        uint16_t nlen = 0;
        if (!UnpackScalarLE(d, o, M, nlen)) return false;
        if (o + nlen > M) return false;
        m.name.assign(reinterpret_cast<const char*>(d + o), nlen); o += nlen;

        if (!UnpackScalarLE(d, o, M, m.flags)) return false;
        return true;
    }
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_InventoryGridResized& m) {
        return ::RiftHandler::Wire::UnpackScalarLE(src, off, len, m.newCapacity);
    }
    inline bool Unpack(const uint8_t* src, size_t& off, size_t len, S2C_InventoryDelta& m) {
        return ::RiftHandler::Wire::UnpackVectorLE(src, off, len, m.rows);
    }

} // namespace RiftHandler::S2C
