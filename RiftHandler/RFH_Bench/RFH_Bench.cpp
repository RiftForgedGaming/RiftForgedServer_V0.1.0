//// tests/RFH_Bench.cpp
//#include <cassert>
//#include <cmath>
//#include <cstdint>
//#include <cstring>
//#include <iostream>
//#include <random>
//#include <string>
//#include <vector>
//#include <chrono>
//
//#include "src/core/c2s_messages/c2s_messages.hpp"
//#include "src/core/s2c_messages/s2c_messages.hpp"
//#include "src/core/common_types/common_types.hpp"
//#include "src/core/serialization/rfh_wire_endian_and_serializers.hpp"
//#include "src/core/serialization/rfh_wire_core.hpp"
//#include "src/core/serialization/"
//
//using RiftHandler::Wire::Pack;
//using RiftHandler::Wire::Unpack;
//namespace S2C = RiftHandler::S2C;
//namespace C2S = RiftHandler::C2S;
//namespace Shared = RiftHandler::Shared;
//
//static inline bool feq(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
//
//struct BenchResult {
//    const char* name{};
//    uint64_t iters{};
//    double seconds{};
//    uint64_t bytes_c2s{};
//    uint64_t bytes_s2c{};
//};
//
//static void print_result(const BenchResult& r) {
//    const double msgs_per_s = r.iters / r.seconds;
//    const double mb_c2s_per_s = (r.bytes_c2s / (1024.0 * 1024.0)) / r.seconds;
//    const double mb_s2c_per_s = (r.bytes_s2c / (1024.0 * 1024.0)) / r.seconds;
//    std::cout << "\n=== " << r.name << " ===\n";
//    std::cout << "iters: " << r.iters << "\n";
//    std::cout << "time:  " << r.seconds << " s\n";
//    std::cout << "rate:  " << msgs_per_s << " msgs/s\n";
//    std::cout << "thru:  " << mb_c2s_per_s << " MB/s (C2S), " << mb_s2c_per_s << " MB/s (S2C)\n";
//}
//
//// ---- Helpers to create plausibly-filled messages (no RNG deps) ----
//static inline C2S::MovementInputMsg make_movement(uint64_t ts, uint32_t seq) {
//    C2S::MovementInputMsg m{};
//    m.client_timestamp_ms = ts;
//    m.input_sequence = seq;
//    m.local_direction_intent = { 1, 0, -1 };
//    m.aim_direction = { 0, 1, 0 };
//    m.is_sprinting = (seq & 1) != 0;
//    m.is_jumping = false;
//    m.is_crouching = (seq & 2) != 0;
//    m.stance = static_cast<uint8_t>((seq % 3));
//    return m;
//}
//static inline C2S::TurnIntentMsg make_turn(uint64_t ts, float delta_deg) {
//    return C2S::TurnIntentMsg{ ts, delta_deg };
//}
//static inline C2S::RiftStepActivationMsg make_rift(uint64_t ts, int variant) {
//    using D = C2S::RiftStepDirectionalIntent;
//    C2S::RiftStepActivationMsg m{
//      ts,
//      (variant % 2) ? D::Intentional_Left : D::Intentional_Forward,
//      Shared::Vec3{ 10.0f + float(variant), 20.0f, 30.0f }
//    };
//    return m;
//}
//static inline C2S::BasicAttackIntentMsg make_basic(uint64_t ts, uint32_t src, uint32_t tgt) {
//    return C2S::BasicAttackIntentMsg{ ts, Shared::Vec3{0,0,1}, src, tgt };
//}
//static inline C2S::UseAbilityMsg make_ability(uint64_t ts, uint16_t abil, uint32_t tgt) {
//    return C2S::UseAbilityMsg{ ts, abil, tgt, Shared::Vec3{ 5,6,7 } };
//}
//static inline C2S::PingMsg make_ping(uint64_t ts) {
//    return C2S::PingMsg{ ts };
//}
//static inline C2S::JoinRequestMsg make_join(uint64_t ts) {
//    C2S::JoinRequestMsg j{};
//    j.client_timestamp_ms = ts;
//    std::memcpy(j.character_id_to_load, "123e4567-e89b-12d3-a456-426614174000", 36);
//    std::memcpy(j.username, "Player_One________________", 32);
//    return j;
//}
//
//// Minimal server “response builder” for each C2S kind we send
//static inline S2C::S2C_ResourceUpdateMsg resp_resource() {
//    return S2C::S2C_ResourceUpdateMsg{ S2C::ResourceType::Will, 50, 100 };
//}
//static inline S2C::S2C_JoinSuccessMsg resp_join_ok() {
//    return S2C::S2C_JoinSuccessMsg{ 123, 60, std::string("welcome!") };
//}
//static inline S2C::S2C_EntityStateUpdateMsg resp_entity(uint32_t id) {
//    S2C::S2C_EntityStateUpdateMsg m{};
//    m.entity_id = id; m.position = { 1,2,3 }; m.current_health = 80; m.max_health = 100;
//    m.current_will = 20; m.max_will = 50; m.server_timestamp_ms = 999; m.animation_state_id = 3;
//    m.active_status_effects = { Shared::StatusEffectCategory::CC_Rooted };
//    return m;
//}
//
//// ---- A realistic mixed pipeline bench: pack C2S -> unpack -> pack S2C -> unpack ----
//static BenchResult bench_pipeline(uint64_t iters) {
//    using clock = std::chrono::high_resolution_clock;
//    std::vector<uint8_t> c2s, s2c;
//    c2s.reserve(128); s2c.reserve(128);
//
//    uint64_t bytes_c2s = 0, bytes_s2c = 0;
//    auto t0 = clock::now();
//
//    for (uint64_t i = 0; i < iters; ++i) {
//        c2s.clear(); s2c.clear();
//
//        // Rotate message types: 0..6
//        switch (i % 7) {
//        case 0: {
//            auto src = make_movement(1111 + i, uint32_t(i));
//                Pack(c2s, src);
//            C2S::MovementInputMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_entity(9);
//            Pack(s2c, rs);
//            S2C::S2C_EntityStateUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 1: {
//            auto src = make_turn(2222 + i, 15.5f);
//            Pack(c2s, src);
//            C2S::TurnIntentMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_resource();
//            Pack(s2c, rs);
//            S2C::S2C_ResourceUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 2: {
//            auto src = make_rift(3333 + i, int(i));
//            Pack(c2s, src);
//            C2S::RiftStepActivationMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_entity(10);
//            Pack(s2c, rs);
//            S2C::S2C_EntityStateUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 3: {
//            auto src = make_basic(4444 + i, 99, 100);
//            Pack(c2s, src);
//            C2S::BasicAttackIntentMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_resource();
//            Pack(s2c, rs);
//            S2C::S2C_ResourceUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 4: {
//            auto src = make_ability(5555 + i, 777, 101);
//            Pack(c2s, src);
//            C2S::UseAbilityMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_entity(11);
//            Pack(s2c, rs);
//            S2C::S2C_EntityStateUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 5: {
//            auto src = make_ping(6666 + i);
//            Pack(c2s, src);
//            C2S::PingMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_resource();
//            Pack(s2c, rs);
//            S2C::S2C_ResourceUpdateMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        case 6: {
//            auto src = make_join(7777 + i);
//            Pack(c2s, src);
//            C2S::JoinRequestMsg dst{}; uint16_t v{};
//            assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//            auto rs = resp_join_ok();
//            Pack(s2c, rs);
//            S2C::S2C_JoinSuccessMsg rd{}; assert(Unpack(s2c.data(), s2c.size(), rd, &v));
//            break;
//        }
//        }
//
//        bytes_c2s += c2s.size();
//        bytes_s2c += s2c.size();
//    }
//
//    auto t1 = clock::now();
//    double secs = std::chrono::duration<double>(t1 - t0).count();
//    return BenchResult{ "RFH Pipeline (C2S→S2C)", iters, secs, bytes_c2s, bytes_s2c };
//}
//
//// ---- Microbench: pack/unpack one specific type repeatedly ----
//template <class MsgSrc, class MsgDst, class MakeFn, class RespMsg, class RespDst>
//static BenchResult bench_pair(const char* name, uint64_t iters, MakeFn make, const RespMsg& resp_proto) {
//    using clock = std::chrono::high_resolution_clock;
//    std::vector<uint8_t> c2s, s2c; c2s.reserve(128); s2c.reserve(128);
//    uint64_t bytes_c2s = 0, bytes_s2c = 0;
//
//    auto t0 = clock::now();
//    for (uint64_t i = 0; i < iters; ++i) {
//        c2s.clear(); s2c.clear();
//        MsgSrc src = make(i);
//        Pack(c2s, src);
//        MsgDst dst{}; uint16_t v{};
//        assert(Unpack(c2s.data(), c2s.size(), dst, &v));
//        // tiny response
//        Pack(s2c, resp_proto);
//        RespDst resp_dst{}; assert(Unpack(s2c.data(), s2c.size(), resp_dst, &v));
//        bytes_c2s += c2s.size(); bytes_s2c += s2c.size();
//    }
//    auto t1 = clock::now();
//    double secs = std::chrono::duration<double>(t1 - t0).count();
//    return BenchResult{ name, iters, secs, bytes_c2s, bytes_s2c };
//}
//
//static void parse_args(int argc, char** argv, uint64_t& iters) {
//    for (int i = 1; i < argc; ++i) {
//        std::string a(argv[i]);
//        if ((a == "--iters" || a == "-n") && i + 1 < argc) {
//            iters = std::stoull(argv[++i]);
//        }
//    }
//}
//
//int main(int argc, char** argv) {
//    uint64_t iters = 200000; // default; tune with --iters N
//    parse_args(argc, argv, iters);
//
//    std::cout << "=== RFH_Bench ===\n";
//    std::cout << "iters: " << iters << "\n";
//
//    // 1) Realistic mixed pipeline
//    auto r0 = bench_pipeline(iters);
//    print_result(r0);
//
//    // 2) Microbenches (optional but handy to spot regressions)
//    auto r1 = bench_pair<C2S::MovementInputMsg, C2S::MovementInputMsg>(
//        "MovementInput roundtrip",
//        iters,
//        [](uint64_t i) { return make_movement(1111 + i, uint32_t(i)); },
//        resp_entity(9)
//    );
//    print_result(r1);
//
//    auto r2 = bench_pair<C2S::RiftStepActivationMsg, C2S::RiftStepActivationMsg, decltype(make_rift), S2C::S2C_EntityStateUpdateMsg, S2C::S2C_EntityStateUpdateMsg>(
//        "RiftStep roundtrip",
//        iters,
//        [](uint64_t i) { return make_rift(3333 + i, int(i)); },
//        resp_entity(10)
//    );
//    print_result(r2);
//
//    auto r3 = bench_pair<C2S::UseAbilityMsg, C2S::UseAbilityMsg, decltype(make_ability), S2C::S2C_ResourceUpdateMsg, S2C::S2C_ResourceUpdateMsg>(
//        "UseAbility roundtrip",
//        iters,
//        [](uint64_t i) { return make_ability(5555 + i, 777, 101); },
//        resp_resource()
//    );
//    print_result(r3);
//
//    // 3) Spot data-integrity asserts (cheap sanity)
//    {
//        std::vector<uint8_t> buf;
//        auto src = make_join(7777);
//        Pack(buf, src);
//        C2S::JoinRequestMsg dst{}; uint16_t ver{}; assert(Unpack(buf.data(), buf.size(), dst, &ver));
//        assert(dst.client_timestamp_ms == 7777);
//        assert(std::memcmp(dst.character_id_to_load, "123e4567-e89b-12d3-a456-426614174000", 36) == 0);
//    }
//
//    std::cout << "\n✔ RFH_Bench completed\n";
//    return 0;
//}
