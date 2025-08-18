// RFH_Bench_Main.cpp – Minimal VS2022 console test for RiftHandler
// Fixes LNK2019 (missing main) by providing an entry point.
// Build: Add to RFH_Bench (Console App). Link against RiftHandler.lib.

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <vector>

#include "rfh_public.hpp"
using namespace RFH;

#define ASSERT_OK(x) do { auto _s = (x); if (_s != Status::OK) { \
    std::cerr << "Status error at line " << __LINE__ << ": " << (int)_s << "\n"; std::exit(1);} } while(0)

static void test_c2s_input_roundtrip() {
    C2S_Input in{ 123456u, 42u, 0xA5A5u, 0.5f, -0.25f, 1.0f, -1.0f };
    uint8_t payload[64]; uint32_t pay_len = 0;
    ASSERT_OK(encode_c2s_input(in, payload, sizeof(payload), &pay_len));

    uint8_t frame[128]; uint32_t frame_len = 0;
    ASSERT_OK(rfh_pack_frame(MsgId::C2S_INPUT, payload, pay_len, frame, sizeof(frame), &frame_len));

    MsgId id; const uint8_t* out_payload = nullptr; uint32_t out_len = 0;
    ASSERT_OK(rfh_unpack_frame(frame, frame_len, &id, &out_payload, &out_len));
    assert(id == MsgId::C2S_INPUT);

    C2S_Input back{}; ASSERT_OK(decode_c2s_input(out_payload, out_len, &back));
    assert(back.tick == in.tick && back.input_seq == in.input_seq && back.buttons == in.buttons);
    assert(back.move_x == in.move_x && back.move_y == in.move_y);
    assert(back.aim_x == in.aim_x && back.aim_y == in.aim_y);
}

static void test_snapshot_roundtrip(uint16_t ents) {
    std::vector<EntityView> v(ents);
    for (uint16_t i = 0; i < ents; ++i) {
        v[i].id = i + 1; v[i].px = float(i) * 0.1f; v[i].py = -float(i) * 0.05f; v[i].pz = 1.0f + i * 0.01f;
        v[i].yaw = float(i) * 0.02f; v[i].anim_state = uint16_t(i % 7);
    }

    S2C_Snapshot_Header hdr{ 777u, 700u, ents };

    std::vector<uint8_t> payload(18u + (uint32_t)ents * 22u);
    uint32_t pay_len = 0; ASSERT_OK(encode_s2c_snapshot(hdr, v.data(), ents, payload.data(), (uint32_t)payload.size(), &pay_len));

    std::vector<uint8_t> frame(11u + pay_len);
    uint32_t frame_len = 0; ASSERT_OK(rfh_pack_frame(MsgId::S2C_SNAPSHOT, payload.data(), pay_len, frame.data(), (uint32_t)frame.size(), &frame_len));

    MsgId id; const uint8_t* out_payload = nullptr; uint32_t out_len = 0; ASSERT_OK(rfh_unpack_frame(frame.data(), frame_len, &id, &out_payload, &out_len));
    assert(id == MsgId::S2C_SNAPSHOT);

    S2C_Snapshot_Header back_hdr{}; std::vector<EntityView> back(ents);
    ASSERT_OK(decode_s2c_snapshot(out_payload, out_len, &back_hdr, back.data(), ents));

    assert(back_hdr.tick == hdr.tick && back_hdr.baseline_tick == hdr.baseline_tick && back_hdr.entity_count == hdr.entity_count);
    for (uint16_t i = 0; i < ents; ++i) {
        assert(back[i].id == v[i].id);
        assert(back[i].px == v[i].px && back[i].py == v[i].py && back[i].pz == v[i].pz);
        assert(back[i].yaw == v[i].yaw && back[i].anim_state == v[i].anim_state);
    }
}

static void test_effect_roundtrip(uint8_t n) {
    std::vector<EffectParam> params(n);
    for (uint8_t i = 0; i < n; ++i) { params[i].key = 100 + i; params[i].value = float(i) * 0.125f; }
    S2C_Effect_Header hdr{ 999u, 17u, n };

    std::vector<uint8_t> payload(11u + n * 8u);
    uint32_t pay_len = 0; ASSERT_OK(encode_s2c_effect(hdr, params.data(), n, payload.data(), (uint32_t)payload.size(), &pay_len));

    std::vector<uint8_t> frame(11u + pay_len); uint32_t frame_len = 0;
    ASSERT_OK(rfh_pack_frame(MsgId::S2C_EFFECT, payload.data(), pay_len, frame.data(), (uint32_t)frame.size(), &frame_len));

    MsgId id; const uint8_t* out_payload = nullptr; uint32_t out_len = 0; ASSERT_OK(rfh_unpack_frame(frame.data(), frame_len, &id, &out_payload, &out_len));
    assert(id == MsgId::S2C_EFFECT);

    S2C_Effect_Header back_hdr{}; std::vector<EffectParam> back(n);
    ASSERT_OK(decode_s2c_effect(out_payload, out_len, &back_hdr, back.data(), n));

    assert(back_hdr.tick == hdr.tick && back_hdr.effect_id == hdr.effect_id && back_hdr.param_count == hdr.param_count);
    for (uint8_t i = 0; i < n; ++i) { assert(back[i].key == params[i].key && back[i].value == params[i].value); }
}

int main() {
    std::cout << "RFH roundtrip tests (schema " << SCHEMA_MAJOR << "." << SCHEMA_MINOR << ")\n";

    test_c2s_input_roundtrip();
    std::cout << "C2S_Input roundtrip: OK\n";

    test_snapshot_roundtrip(0);
    test_snapshot_roundtrip(5);
    test_snapshot_roundtrip(64);
    std::cout << "S2C_Snapshot roundtrips: OK\n";

    test_effect_roundtrip(0);
    test_effect_roundtrip(3);
    std::cout << "S2C_Effect roundtrips: OK\n";

    std::cout << "ALL TESTS PASSED\n";
    return 0;
}
