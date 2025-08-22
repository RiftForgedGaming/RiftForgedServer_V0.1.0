// ===================== rfh_public.cpp =====================
#include "pch.h"
#include "../../include/RiftHandler/rfh_public.hpp"
#include <cstring>
#include <limits>
#include <type_traits>

namespace RiftHandler {

    // ===============================
    // Little-endian helpers
    // ===============================
    static inline void w16(uint8_t* p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    }
    static inline void w32(uint8_t* p, uint32_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    }
    static inline void w64(uint8_t* p, uint64_t v) {
        w32(p, static_cast<uint32_t>(v & 0xFFFFFFFFull));
        w32(p + 4, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFull));
    }

    static inline uint16_t r16(const uint8_t* p) {
        return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8));
    }
    static inline uint32_t r32(const uint8_t* p) {
        return (uint32_t(p[0])) |
            (uint32_t(p[1]) << 8) |
            (uint32_t(p[2]) << 16) |
            (uint32_t(p[3]) << 24);
    }
    static inline uint64_t r64(const uint8_t* p) {
        return uint64_t(r32(p)) | (uint64_t(r32(p + 4)) << 32);
    }

    static inline void wf32(uint8_t* p, float f) {
        static_assert(sizeof(float) == 4, "float must be 32-bit IEEE 754");
        uint32_t u;
        std::memcpy(&u, &f, sizeof(u)); // strict-alias safe
        w32(p, u);
    }

    static inline float rf32(const uint8_t* p) {
        uint32_t u = r32(p);
        float f;
        std::memcpy(&f, &u, sizeof(f));
        return f;
    }

    // ===============================
    // Frame pack/unpack
    // ===============================
    Status rfh_pack_frame(MsgId id,
        const uint8_t* payload, uint32_t payload_len,
        uint8_t* out_buf, uint32_t out_cap, uint32_t* out_len)
    {
        if (!out_buf || !out_len) return Status::ERR_FORMAT;

        // Header size = 2+2+2+4+1 = 11 bytes
        const uint32_t header_size = 11u;
        if (out_cap < header_size || (header_size + payload_len) < header_size)
            return Status::ERR_BOUNDS;

        uint8_t* p = out_buf;
        w16(p + 0, SCHEMA_MAJOR);
        w16(p + 2, SCHEMA_MINOR);
        w16(p + 4, static_cast<uint16_t>(id));
        w32(p + 6, payload_len);
        p[10] = 0; // flags (bit0=compressed) -> 0 here; RiftNet may modify inside AEAD arena

        if (payload_len) {
            std::memcpy(p + header_size, payload, payload_len);
        }
        *out_len = header_size + payload_len;
        return Status::OK;
    }

    Status rfh_unpack_frame(const uint8_t* buf, uint32_t len,
        MsgId* out_id,
        const uint8_t** out_payload, uint32_t* out_payload_len,
        uint16_t* out_schema_major,
        uint16_t* out_schema_minor,
        uint8_t* out_flags)
    {
        if (!buf || len < 11u || !out_id || !out_payload || !out_payload_len)
            return Status::ERR_FORMAT;

        const uint8_t* p = buf;
        const uint16_t major = r16(p + 0);
        const uint16_t minor = r16(p + 2);
        const uint16_t mid = r16(p + 4);
        const uint32_t plen = r32(p + 6);
        const uint8_t  flags = p[10];

        if (out_schema_major) *out_schema_major = major;
        if (out_schema_minor) *out_schema_minor = minor;
        if (out_flags)        *out_flags = flags;

        // Enforce version policy: major must match, minor <= current
        if (major != SCHEMA_MAJOR || minor > SCHEMA_MINOR)
            return Status::ERR_VERSION;

        // Must be already decompressed by Net layer (bit0==0)
        if ((flags & 0x1) != 0)
            return Status::ERR_FORMAT;

        // Bounds
        const uint32_t header_size = 11u;
        if (len < header_size) return Status::ERR_BOUNDS;
        if (plen > (len - header_size)) return Status::ERR_BOUNDS;

        switch (static_cast<MsgId>(mid)) {
        case MsgId::C2S_INPUT:
        case MsgId::S2C_SNAPSHOT:
        case MsgId::S2C_EFFECT:
            *out_id = static_cast<MsgId>(mid);
            break;
        default:
            return Status::ERR_MSGID;
        }

        *out_payload = p + header_size;
        *out_payload_len = plen;
        return Status::OK;
    }

    Status rfh_upgrade_inplace(void* /*mutable_payload*/, uint32_t* /*inout_len*/,
        uint16_t from_major, uint16_t from_minor)
    {
        // Policy: 1.0 → 1.0 is a no-op; any other major is unsupported here.
        if (from_major != SCHEMA_MAJOR) return Status::ERR_VERSION;
        if (from_minor > SCHEMA_MINOR)  return Status::ERR_VERSION;
        return Status::OK;
    }

    // ===============================
    // Payload encoders/decoders
    // ===============================

    // ---- C2S_Input ----
    Status encode_c2s_input(const C2S_Input& in,
        uint8_t* out, uint32_t cap, uint32_t* out_len)
    {
        if (!out || !out_len) return Status::ERR_FORMAT;
        const uint32_t need = 8 + 4 + 4 + 4 + 4 + 4 + 4; // 32 bytes
        if (cap < need) return Status::ERR_BOUNDS;

        uint8_t* p = out;
        w64(p + 0, in.tick);
        w32(p + 8, in.input_seq);
        w32(p + 12, in.buttons);
        wf32(p + 16, in.move_x);
        wf32(p + 20, in.move_y);
        wf32(p + 24, in.aim_x);
        wf32(p + 28, in.aim_y);

        *out_len = need;
        return Status::OK;
    }

    Status decode_c2s_input(const uint8_t* payload, uint32_t len,
        C2S_Input* out)
    {
        if (!payload || !out) return Status::ERR_FORMAT;
        if (len != 32u) return Status::ERR_FORMAT;

        out->tick = r64(payload + 0);
        out->input_seq = r32(payload + 8);
        out->buttons = r32(payload + 12);
        out->move_x = rf32(payload + 16);
        out->move_y = rf32(payload + 20);
        out->aim_x = rf32(payload + 24);
        out->aim_y = rf32(payload + 28);
        return Status::OK;
    }

    // ---- S2C_Snapshot ----
    // Payload layout:
    //   u64 tick
    //   u64 baseline_tick
    //   u16 entity_count
    //   repeat entity_count times:
    //       u32 id
    //       f32 px, f32 py, f32 pz
    //       f32 yaw
    //       u16 anim_state

    static constexpr uint32_t SNAPSHOT_HEADER_BYTES = 8u + 8u + 2u;     // 18
    static constexpr uint32_t SNAPSHOT_ROW_BYTES = 4u + 4u + 4u + 4u + 4u + 2u; // 22

    Status encode_s2c_snapshot(const S2C_Snapshot_Header& hdr,
        const EntityView* ents, uint16_t count,
        uint8_t* out, uint32_t cap, uint32_t* out_len)
    {
        if (!out || !out_len) return Status::ERR_FORMAT;
        if ((count != hdr.entity_count) || (count > MAX_ENTITIES_PER_SNAPSHOT))
            return Status::ERR_FORMAT;
        if (count > 0 && !ents) return Status::ERR_FORMAT;

        const uint32_t need = SNAPSHOT_HEADER_BYTES + (uint32_t)count * SNAPSHOT_ROW_BYTES;
        if (cap < need) return Status::ERR_BOUNDS;

        uint8_t* p = out;
        w64(p + 0, hdr.tick);
        w64(p + 8, hdr.baseline_tick);
        w16(p + 16, hdr.entity_count);

        uint32_t off = SNAPSHOT_HEADER_BYTES;
        for (uint16_t i = 0; i < count; ++i) {
            const EntityView& e = ents[i];
            w32(p + off + 0, e.id);
            wf32(p + off + 4, e.px);
            wf32(p + off + 8, e.py);
            wf32(p + off + 12, e.pz);
            wf32(p + off + 16, e.yaw);
            w16(p + off + 20, e.anim_state);
            off += SNAPSHOT_ROW_BYTES;
        }
        *out_len = need;
        return Status::OK;
    }

    Status decode_s2c_snapshot(const uint8_t* payload, uint32_t len,
        S2C_Snapshot_Header* hdr_out,
        EntityView* ents_out, uint16_t ents_cap)
    {
        if (!payload || !hdr_out) return Status::ERR_FORMAT;
        if (len < SNAPSHOT_HEADER_BYTES) return Status::ERR_FORMAT;

        S2C_Snapshot_Header hdr;
        hdr.tick = r64(payload + 0);
        hdr.baseline_tick = r64(payload + 8);
        hdr.entity_count = r16(payload + 16);

        if (hdr.entity_count > MAX_ENTITIES_PER_SNAPSHOT) return Status::ERR_FORMAT;

        const uint32_t need = SNAPSHOT_HEADER_BYTES + uint32_t(hdr.entity_count) * SNAPSHOT_ROW_BYTES;
        if (len != need) return Status::ERR_FORMAT;

        if (hdr.entity_count > ents_cap || (!ents_out && hdr.entity_count != 0))
            return Status::ERR_BOUNDS;

        uint32_t off = SNAPSHOT_HEADER_BYTES;
        for (uint16_t i = 0; i < hdr.entity_count; ++i) {
            EntityView& e = ents_out[i];
            e.id = r32(payload + off + 0);
            e.px = rf32(payload + off + 4);
            e.py = rf32(payload + off + 8);
            e.pz = rf32(payload + off + 12);
            e.yaw = rf32(payload + off + 16);
            e.anim_state = r16(payload + off + 20);
            off += SNAPSHOT_ROW_BYTES;
        }

        *hdr_out = hdr;
        return Status::OK;
    }

    // ---- S2C_Effect ----
    // Payload layout:
    //   u64 tick
    //   u16 effect_id
    //   u8  param_count
    //   repeat param_count times:
    //       u32 key
    //       f32 value
    Status encode_s2c_effect(const S2C_Effect_Header& hdr,
        const S2C::EffectParam* params, uint8_t count,
        uint8_t* out, uint32_t cap, uint32_t* out_len)
    {
        if (!out || !out_len) return Status::ERR_FORMAT;
        if (count != hdr.param_count || count > MAX_EFFECT_PARAMS) return Status::ERR_FORMAT;
        if (count > 0 && !params) return Status::ERR_FORMAT;

        const uint32_t row = 4 + 4; // 8 bytes each
        const uint32_t need = 8 + 2 + 1 + uint32_t(count) * row;
        if (cap < need) return Status::ERR_BOUNDS;

        uint8_t* p = out;
        w64(p + 0, hdr.tick);
        w16(p + 8, hdr.effect_id);
        p[10] = hdr.param_count;

        uint32_t off = 11;
        for (uint8_t i = 0; i < count; ++i) {
            w32(p + off + 0, params[i].key);
            wf32(p + off + 4, params[i].value);
            off += row;
        }
        *out_len = need;
        return Status::OK;
    }

    Status decode_s2c_effect(const uint8_t* payload, uint32_t len,
        S2C_Effect_Header* hdr_out,
        S2C::EffectParam* params_out, uint8_t params_cap)
    {
        if (!payload || !hdr_out) return Status::ERR_FORMAT;
        if (len < 11u) return Status::ERR_FORMAT;

        S2C_Effect_Header hdr;
        hdr.tick = r64(payload + 0);
        hdr.effect_id = r16(payload + 8);
        hdr.param_count = payload[10];

        if (hdr.param_count > MAX_EFFECT_PARAMS) return Status::ERR_FORMAT;

        const uint32_t row = 8u;
        const uint32_t need = 11u + uint32_t(hdr.param_count) * row;
        if (len != need) return Status::ERR_FORMAT;

        if (hdr.param_count > params_cap || (!params_out && hdr.param_count != 0))
            return Status::ERR_BOUNDS;

        uint32_t off = 11u;
        for (uint8_t i = 0; i < hdr.param_count; ++i) {
            params_out[i].key = r32(payload + off + 0);
            params_out[i].value = rf32(payload + off + 4);
            off += row;
        }
        *hdr_out = hdr;
        return Status::OK;
    }

} // namespace RFH
