// =============================================================
// RiftHandler (RFH) v1 — Public API (VS2022, header + impl)
// Build: create a Static Library project "RiftHandler" and add
//        these two files. Consumers: add include dir + link the .lib.
// Notes: Little-endian on-wire, schema v1.0, compression flag is
//        inside the frame and MUST be cleared before rfh_unpack_frame.
// =============================================================

// ===================== rfh_public.hpp =====================
#pragma once
#include <cstdint>
#include <cstddef>

namespace RFH {

    // ======================================================
    // Versioning & limits
    // ======================================================
    static constexpr uint16_t SCHEMA_MAJOR = 1;
    static constexpr uint16_t SCHEMA_MINOR = 0;

    static constexpr uint16_t MAX_ENTITIES_PER_SNAPSHOT = 4096;
    static constexpr uint8_t  MAX_EFFECT_PARAMS = 8;

    // ======================================================
    // Status / Message IDs
    // ======================================================
    enum class Status : int32_t {
        OK = 0,
        ERR_BOUNDS,
        ERR_VERSION,
        ERR_MSGID,
        ERR_FORMAT,
    };

    enum class MsgId : uint16_t {
        C2S_INPUT = 1,
        S2C_SNAPSHOT = 2,
        S2C_EFFECT = 3,
    };

    // ======================================================
    // Typed message structs (host-side, not wire-packed)
    // ======================================================

    struct C2S_Input {
        uint64_t tick;       // target server tick
        uint32_t input_seq;  // client-local input seq
        uint32_t buttons;    // bitmask
        float    move_x, move_y;
        float    aim_x, aim_y;
    };

    struct EntityView {
        uint32_t id;
        float    px, py, pz;
        float    yaw;          // radians
        uint16_t anim_state;   // small enum
    };

    struct S2C_Snapshot_Header {
        uint64_t tick;
        uint64_t baseline_tick;
        uint16_t entity_count; // # of EntityView entries
    };

    struct EffectParam {
        uint32_t key;
        float    value;
    };

    struct S2C_Effect_Header {
        uint64_t tick;
        uint16_t effect_id;
        uint8_t  param_count; // # of EffectParam entries
    };

    // ======================================================
    // Frame pack/unpack (HandlerFrame)
    //   Layout (little-endian):
    //     u16 schema_major
    //     u16 schema_minor
    //     u16 msg_id
    //     u32 payload_len
    //     u8  flags   (bit0=compressed; MUST be 0 when calling rfh_unpack_frame)
    //     bytes payload[payload_len]
    // ======================================================

    Status rfh_pack_frame(MsgId id,
        const uint8_t* payload, uint32_t payload_len,
        uint8_t* out_buf, uint32_t out_cap, uint32_t* out_len);

    Status rfh_unpack_frame(const uint8_t* buf, uint32_t len,
        MsgId* out_id,
        const uint8_t** out_payload, uint32_t* out_payload_len,
        uint16_t* out_schema_major = nullptr,
        uint16_t* out_schema_minor = nullptr,
        uint8_t* out_flags = nullptr);

    // Minor-version upgrader stub (pass-through for 1.0 → 1.0)
    Status rfh_upgrade_inplace(void* /*mutable_payload*/, uint32_t* /*inout_len*/,
        uint16_t from_major, uint16_t from_minor);

    // ======================================================
    // Payload encoders/decoders (typed ↔ wire payload bytes)
    // ======================================================

    // C2S_Input
    Status encode_c2s_input(const C2S_Input& in,
        uint8_t* out, uint32_t cap, uint32_t* out_len);

    Status decode_c2s_input(const uint8_t* payload, uint32_t len,
        C2S_Input* out);

    // S2C_Snapshot (header + N EntityView rows)
    Status encode_s2c_snapshot(const S2C_Snapshot_Header& hdr,
        const EntityView* ents, uint16_t count,
        uint8_t* out, uint32_t cap, uint32_t* out_len);

    Status decode_s2c_snapshot(const uint8_t* payload, uint32_t len,
        S2C_Snapshot_Header* hdr_out,
        EntityView* ents_out, uint16_t ents_cap);

    // S2C_Effect (header + N params)
    Status encode_s2c_effect(const S2C_Effect_Header& hdr,
        const EffectParam* params, uint8_t count,
        uint8_t* out, uint32_t cap, uint32_t* out_len);

    Status decode_s2c_effect(const uint8_t* payload, uint32_t len,
        S2C_Effect_Header* hdr_out,
        EffectParam* params_out, uint8_t params_cap);

} // namespace RFH