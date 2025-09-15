// File: s2c_messages_pack_impl.cpp
// Implementations of Pack/Unpack declared in S2C message structs.
// Adjust include paths to your layout.
#include "pch.h"
//#include <cstddef>
//#include <utility>
//#include <vector>
//#include <cstdint>
//
//#include "../s2c_messages/s2c_messages.hpp"                 // <- adjust to your path
//#include "../../../include/serialization/SerializeUtils.hpp"// <- adjust to your path
//
//using namespace SerializeUtils;
//
//namespace RiftHandler::S2C {
//
//    // ----- local helpers for quantized types -----
//    namespace {
//        inline void PackQPos3(std::vector<uint8_t>& out, const QPos3& p) {
//            PackScalar(out, p.x); PackScalar(out, p.y); PackScalar(out, p.z);
//        }
//        inline bool UnpackQPos3(const uint8_t* data, size_t& off, size_t max, QPos3& p) {
//            return UnpackScalar(data, off, max, p.x)
//                && UnpackScalar(data, off, max, p.y)
//                && UnpackScalar(data, off, max, p.z);
//        }
//        inline void PackQQuat(std::vector<uint8_t>& out, const QQuat& q) {
//            PackScalar(out, q.x); PackScalar(out, q.y); PackScalar(out, q.z); PackScalar(out, q.w);
//        }
//        inline bool UnpackQQuat(const uint8_t* data, size_t& off, size_t max, QQuat& q) {
//            return UnpackScalar(data, off, max, q.x)
//                && UnpackScalar(data, off, max, q.y)
//                && UnpackScalar(data, off, max, q.z)
//                && UnpackScalar(data, off, max, q.w);
//        }
//
//        // EffectParam (simple POD)
//        inline void PackEffectParam(std::vector<uint8_t>& out, const EffectParam& p) {
//            PackScalar(out, p.key);
//            PackScalar(out, p.value);
//        }
//        inline bool UnpackEffectParam(const uint8_t* data, size_t& off, size_t max, EffectParam& p) {
//            return UnpackScalar(data, off, max, p.key)
//                && UnpackScalar(data, off, max, p.value);
//        }
//
//        // RiftStepEffectPayload (no member Pack/Unpack required)
//        inline void PackRiftStepEffectPayload(std::vector<uint8_t>& out, const RiftStepEffectPayload& e) {
//            PackEnum(out, e.kind);          // u8
//            PackScalar(out, e.effect_tag);  // u32
//            PackScalar(out, e.lod);         // u8
//            // params
//            const uint32_t n = static_cast<uint32_t>(e.params.size());
//            PackScalar(out, n);
//            for (const auto& pr : e.params) {
//                PackEffectParam(out, pr);
//            }
//        }
//        inline bool UnpackRiftStepEffectPayload(const uint8_t* data, size_t& off, size_t max, RiftStepEffectPayload& e) {
//            if (!UnpackEnum(data, off, max, e.kind))   return false;
//            if (!UnpackScalar(data, off, max, e.effect_tag)) return false;
//            if (!UnpackScalar(data, off, max, e.lod))  return false;
//            uint32_t n = 0;
//            if (!UnpackScalar(data, off, max, n))      return false;
//            e.params.resize(n);
//            for (uint32_t i = 0; i < n; ++i) {
//                if (!UnpackEffectParam(data, off, max, e.params[i])) return false;
//            }
//            return true;
//        }
//
//        // EffectData (no member Pack/Unpack required)
//        inline void PackEffectData(std::vector<uint8_t>& out, const EffectData& e) {
//            PackScalar(out, e.effect_tag);  // u32
//            PackScalar(out, e.variant);     // u8
//            PackScalar(out, e.lod);         // u8
//            const uint32_t n = static_cast<uint32_t>(e.params.size());
//            PackScalar(out, n);
//            for (const auto& pr : e.params) {
//                PackEffectParam(out, pr);
//            }
//        }
//        inline bool UnpackEffectData(const uint8_t* data, size_t& off, size_t max, EffectData& e) {
//            if (!UnpackScalar(data, off, max, e.effect_tag)) return false;
//            if (!UnpackScalar(data, off, max, e.variant))    return false;
//            if (!UnpackScalar(data, off, max, e.lod))        return false;
//            uint32_t n = 0;
//            if (!UnpackScalar(data, off, max, n))            return false;
//            e.params.resize(n);
//            for (uint32_t i = 0; i < n; ++i) {
//                if (!UnpackEffectParam(data, off, max, e.params[i])) return false;
//            }
//            return true;
//        }
//    } // anon
//
//    // ========================= EffectParam =========================
//    void EffectParam::Pack(std::vector<uint8_t>& out) const {
//        PackEffectParam(out, *this);
//    }
//    bool EffectParam::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
//        return UnpackEffectParam(data, offset, max_len, *this);
//    }
//
//    // ========================= EffectData =========================
//    void EffectData::Pack(std::vector<uint8_t>& out) const {
//        PackEffectData(out, *this);
//    }
//    bool EffectData::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
//        return UnpackEffectData(data, offset, max_len, *this);
//    }
//
//    // ========================= EntityState =========================
//    void EntityState::Pack(std::vector<uint8_t>& out) const {
//        PackScalar(out, id);                 // u64
//        PackQPos3(out, pos);                 // i32*3
//        PackQQuat(out, rot);                 // i16*4
//        PackScalar(out, current_health);     // u16
//        PackScalar(out, max_health);         // u16
//        PackScalar(out, current_will);       // u16
//        PackScalar(out, max_will);           // u16
//        PackEnum(out, anim);               // underlying u16
//        PackScalar(out, status_bits);        // u64
//        PackScalar(out, flags);              // u8
//    }
//    bool EntityState::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
//        if (!UnpackScalar(data, offset, max_len, id))            return false;
//        if (!UnpackQPos3(data, offset, max_len, pos))            return false;
//        if (!UnpackQQuat(data, offset, max_len, rot))            return false;
//        if (!UnpackScalar(data, offset, max_len, current_health))return false;
//        if (!UnpackScalar(data, offset, max_len, max_health))    return false;
//        if (!UnpackScalar(data, offset, max_len, current_will))  return false;
//        if (!UnpackScalar(data, offset, max_len, max_will))      return false;
//        if (!UnpackEnum(data, offset, max_len, anim))            return false;
//        if (!UnpackScalar(data, offset, max_len, status_bits))   return false;
//        if (!UnpackScalar(data, offset, max_len, flags))         return false;
//        return true;
//    }
//
//    // ========================= SnapshotMsg =========================
//    void SnapshotMsg::Pack(std::vector<uint8_t>& out) const {
//        PackScalar(out, server_tick); // u32
//        const uint32_t n = static_cast<uint32_t>(entity_states.size());
//        PackScalar(out, n);
//        for (const auto& e : entity_states) {
//            e.Pack(out);
//        }
//    }
//    bool SnapshotMsg::Unpack(const uint8_t* data, size_t max_len) {
//        size_t off = 0;
//        if (!UnpackScalar(data, off, max_len, server_tick)) return false;
//        uint32_t n = 0;
//        if (!UnpackScalar(data, off, max_len, n))          return false;
//        entity_states.resize(n);
//        for (uint32_t i = 0; i < n; ++i) {
//            if (!entity_states[i].Unpack(data, off, max_len)) return false;
//        }
//        return (off == max_len); // require exact consumption
//    }
//
//    // ========================= S2C_RiftStep =========================
//    void S2C_RiftStep::Pack(std::vector<uint8_t>& out) const {
//        PackScalar(out, server_tick);              // u32
//        PackScalar(out, instigator_entity_id);     // u64
//        PackQPos3(out, actual_start_position);
//        PackQPos3(out, calculated_target_position);
//        PackQPos3(out, actual_final_position);
//        PackScalar(out, cosmetic_travel_ms);       // u16
//
//        PackScalar(out, vfx_start_tag);            // u32
//        PackScalar(out, vfx_travel_tag);           // u32
//        PackScalar(out, vfx_end_tag);              // u32
//
//        // entry_effects
//        const uint32_t ne = static_cast<uint32_t>(entry_effects.size());
//        PackScalar(out, ne);
//        for (const auto& ef : entry_effects) PackRiftStepEffectPayload(out, ef);
//
//        // exit_effects
//        const uint32_t nx = static_cast<uint32_t>(exit_effects.size());
//        PackScalar(out, nx);
//        for (const auto& ef : exit_effects) PackRiftStepEffectPayload(out, ef);
//    }
//    bool S2C_RiftStep::Unpack(const uint8_t* data, size_t max_len) {
//        size_t off = 0;
//        if (!UnpackScalar(data, off, max_len, server_tick))          return false;
//        if (!UnpackScalar(data, off, max_len, instigator_entity_id)) return false;
//        if (!UnpackQPos3(data, off, max_len, actual_start_position)) return false;
//        if (!UnpackQPos3(data, off, max_len, calculated_target_position)) return false;
//        if (!UnpackQPos3(data, off, max_len, actual_final_position)) return false;
//        if (!UnpackScalar(data, off, max_len, cosmetic_travel_ms))   return false;
//
//        if (!UnpackScalar(data, off, max_len, vfx_start_tag))        return false;
//        if (!UnpackScalar(data, off, max_len, vfx_travel_tag))       return false;
//        if (!UnpackScalar(data, off, max_len, vfx_end_tag))          return false;
//
//        uint32_t ne = 0;
//        if (!UnpackScalar(data, off, max_len, ne)) return false;
//        entry_effects.resize(ne);
//        for (uint32_t i = 0; i < ne; ++i) {
//            if (!UnpackRiftStepEffectPayload(data, off, max_len, entry_effects[i])) return false;
//        }
//
//        uint32_t nx = 0;
//        if (!UnpackScalar(data, off, max_len, nx)) return false;
//        exit_effects.resize(nx);
//        for (uint32_t i = 0; i < nx; ++i) {
//            if (!UnpackRiftStepEffectPayload(data, off, max_len, exit_effects[i])) return false;
//        }
//
//        return (off == max_len);
//    }
//
//    // ========================= S2C_SpawnEffect =========================
//    void S2C_SpawnEffect::Pack(std::vector<uint8_t>& out) const {
//        PackScalar(out, server_tick);      // u32
//        PackScalar(out, source_entity_id); // u64
//        PackScalar(out, target_entity_id); // u64
//        PackQPos3(out, position);          // i32*3
//        PackScalar(out, dir_x);            // i16
//        PackScalar(out, dir_y);            // i16
//        PackScalar(out, dir_z);            // i16
//        PackScalar(out, lifespan_ms);      // u16
//        PackScalar(out, flags);            // u16
//
//        const uint32_t n = static_cast<uint32_t>(effects.size());
//        PackScalar(out, n);
//        for (const auto& e : effects) PackEffectData(out, e);
//    }
//    bool S2C_SpawnEffect::Unpack(const uint8_t* data, size_t max_len) {
//        size_t off = 0;
//        if (!UnpackScalar(data, off, max_len, server_tick))      return false;
//        if (!UnpackScalar(data, off, max_len, source_entity_id)) return false;
//        if (!UnpackScalar(data, off, max_len, target_entity_id)) return false;
//        if (!UnpackQPos3(data, off, max_len, position))          return false;
//        if (!UnpackScalar(data, off, max_len, dir_x))            return false;
//        if (!UnpackScalar(data, off, max_len, dir_y))            return false;
//        if (!UnpackScalar(data, off, max_len, dir_z))            return false;
//        if (!UnpackScalar(data, off, max_len, lifespan_ms))      return false;
//        if (!UnpackScalar(data, off, max_len, flags))            return false;
//
//        uint32_t n = 0;
//        if (!UnpackScalar(data, off, max_len, n)) return false;
//        effects.resize(n);
//        for (uint32_t i = 0; i < n; ++i) {
//            if (!UnpackEffectData(data, off, max_len, effects[i])) return false;
//        }
//        return (off == max_len);
//    }
//
//} // namespace RiftHandler::S2C