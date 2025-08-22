// =========================== RFS_Test.cpp (Console App) ===========================
// Build as a Console App, add Project References to: RiftState, RiftHandler
// Preprocessor (optional): define RFS_USE_LEGACY_STATE=1 to use old RFS::State path

#include <cassert>
#include <cstdint>
#include <iostream>
#include <vector>
#include <algorithm>
#include <concepts>
#include <utility>

#include "RiftState.hpp"   // new RF::RiftState API
#include "rfh_public.hpp"  // from RiftHandler (EntityView, headers, encode/pack APIs)

#ifndef RFS_USE_LEGACY_STATE
#define RFS_USE_LEGACY_STATE 0
#endif

// ----------------------- Helpers -----------------------
static uint64_t fnv1a64(const void* data, size_t len, uint64_t seed = 1469598103934665603ull) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

template <class T>
static inline uint64_t mix_hash(uint64_t h, const T& v) {
    return fnv1a64(&v, sizeof(T), h);
}

int main() {
#if RFS_USE_LEGACY_STATE
    using namespace RFS;              // legacy
    using namespace RiftHandler;

    State s; s.reserve(128);

    // Create and populate some entities
    const int N = 64;
    std::vector<uint32_t> ids; ids.reserve(N);
    for (int i = 0; i < N; ++i) {
        uint32_t id = s.create(); ids.push_back(id);
        Transform t{ float(i) * 0.1f, -float(i) * 0.05f, 1.0f + i * 0.01f, float(i) * 0.02f };
        Anim a{ uint16_t(i % 7) };
        bool ok1 = s.set_transform(id, t);
        bool ok2 = s.set_anim(id, a);
        assert(ok1 && ok2);
    }

    // Build canonical EntityView array
    std::vector<EntityView> views; views.reserve(N);
    s.enumerate_views([&](uint32_t id, const Transform& t, const Anim& a) {
        EntityView v{};
        v.id = id; v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw; v.anim_state = a.state;
        views.push_back(v); return true;
        });

    // Encode snapshot via RFH and decode back
    S2C_Snapshot_Header hdr{ 777u, 700u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
    uint32_t pay_len = 0;
    auto st = encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
        payload.data(), (uint32_t)payload.size(), &pay_len);
    assert(st == Status::OK);

    std::vector<uint8_t> frame(11u + pay_len); uint32_t frame_len = 0;
    assert(rfh_pack_frame(MsgId::S2C_SNAPSHOT, payload.data(), pay_len,
        frame.data(), (uint32_t)frame.size(), &frame_len) == Status::OK);

    MsgId mid; const uint8_t* out_payload = nullptr; uint32_t out_len = 0;
    assert(rfh_unpack_frame(frame.data(), frame_len, &mid, &out_payload, &out_len) == Status::OK && mid == MsgId::S2C_SNAPSHOT);

    S2C_Snapshot_Header back_hdr{}; std::vector<EntityView> back(views.size());
    assert(decode_s2c_snapshot(out_payload, out_len, &back_hdr, back.data(), (uint16_t)back.size()) == Status::OK);

    // Verify round-trip
    assert(back_hdr.entity_count == views.size());
    for (size_t i = 0; i < views.size(); ++i) {
        assert(back[i].id == views[i].id);
        assert(back[i].px == views[i].px && back[i].py == views[i].py && back[i].pz == views[i].pz);
        assert(back[i].yaw == views[i].yaw && back[i].anim_state == views[i].anim_state);
    }

    const uint64_t hash_before = s.state_hash();

    // Destroy a couple, ensure hash changes
    s.destroy(ids[3]); s.destroy(ids[7]);
    const uint64_t hash_after = s.state_hash();
    assert(hash_after != hash_before);

    std::cout << "RiftState (legacy) snapshot+hash test: OK\n";
    return 0;

#else
    using namespace RF;               // new
    using namespace RiftHandler;

    RiftState s;

    // Create and populate some entities using the new API
    const int N = 64;
    std::vector<EntityID> eids; eids.reserve(N);

    for (int i = 0; i < N; ++i) {
        // Use monsters here to avoid needing real clients; adjust if you prefer players.
        MonsterCreateParams mp{};
        // Assumes ArchetypeID is constructible from an integer; tweak if it's an enum or strong typedef
        mp.archetype_id = ArchetypeID{ 1 };
        mp.initial_transform = Transform{ float(i) * 0.1f, -float(i) * 0.05f, 1.0f + i * 0.01f, float(i) * 0.02f };
        mp.level = 1 + (i % 5);
        EntityID eid = s.create_monster(mp);
        eids.push_back(eid);
    }

    // Build canonical EntityView array from new API (Transform present; anim_state set to 0 unless you add get_anim)
    std::vector<EntityView> views; views.reserve(N);
    s.for_each_entity([&](EntityID id) {
        Transform t{};
        if (!s.get_transform(id, t)) return; // skip if missing
        EntityView v{};
        // Convert EntityID to u32 for network view; prefer .index() if you use gen/index IDs
        // Provide both common accessors—adjust if your EntityID differs.
        if constexpr (requires(const EntityID & e) { { e.index() } -> std::convertible_to<uint32_t>; }) {
            v.id = id.index();
        }
        else if constexpr (requires(const EntityID & e) { { e.value() } -> std::convertible_to<uint32_t>; }) {
            v.id = id.value();
        }
        else {
            // If EntityID is implicitly convertible, this will work; otherwise add a proper accessor.
            v.id = static_cast<uint32_t>(id);
        }
        v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;
        v.anim_state = 0; // TODO: wire up when AnimComponent + get_anim(...) exists
        views.push_back(v);
        });

    // Encode snapshot via RFH and decode back
    S2C_Snapshot_Header hdr{ 777u, 700u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
    uint32_t pay_len = 0;
    auto st = encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
        payload.data(), (uint32_t)payload.size(), &pay_len);
    assert(st == Status::OK);

    std::vector<uint8_t> frame(11u + pay_len); uint32_t frame_len = 0;
    assert(rfh_pack_frame(MsgId::S2C_SNAPSHOT, payload.data(), pay_len,
        frame.data(), (uint32_t)frame.size(), &frame_len) == Status::OK);

    MsgId mid; const uint8_t* out_payload = nullptr; uint32_t out_len = 0;
    assert(rfh_unpack_frame(frame.data(), frame_len, &mid, &out_payload, &out_len) == Status::OK && mid == MsgId::S2C_SNAPSHOT);

    S2C_Snapshot_Header back_hdr{}; std::vector<EntityView> back(views.size());
    assert(decode_s2c_snapshot(out_payload, out_len, &back_hdr, back.data(), (uint16_t)back.size()) == Status::OK);

    // Verify round-trip
    assert(back_hdr.entity_count == views.size());
    for (size_t i = 0; i < views.size(); ++i) {
        assert(back[i].id == views[i].id);
        assert(back[i].px == views[i].px && back[i].py == views[i].py && back[i].pz == views[i].pz);
        assert(back[i].yaw == views[i].yaw && back[i].anim_state == views[i].anim_state);
    }

    // Canonical hash across current state (stable w.r.t. entity ID ordering):
    // We rebuild from views to avoid depending on a private state_hash impl.
    std::sort(views.begin(), views.end(), [](const EntityView& a, const EntityView& b) { return a.id < b.id; });
    uint64_t H_before = 1469598103934665603ull;
    for (const auto& v : views) {
        H_before = mix_hash(H_before, v.id);
        H_before = mix_hash(H_before, v.px);
        H_before = mix_hash(H_before, v.py);
        H_before = mix_hash(H_before, v.pz);
        H_before = mix_hash(H_before, v.yaw);
        H_before = mix_hash(H_before, v.anim_state);
    }

    // Destroy a couple of entities and ensure the canonical hash changes
    s.destroy_entity(eids[3]);
    s.destroy_entity(eids[7]);
    s.flush_destruction_queue();

    // Rebuild views after destruction
    std::vector<EntityView> views2; views2.reserve(N);
    s.for_each_entity([&](EntityID id) {
        Transform t{};
        if (!s.get_transform(id, t)) return;
        EntityView v{};
        if constexpr (requires(const EntityID & e) { { e.index() } -> std::convertible_to<uint32_t>; }) {
            v.id = id.index();
        }
        else if constexpr (requires(const EntityID & e) { { e.value() } -> std::convertible_to<uint32_t>; }) {
            v.id = id.value();
        }
        else {
            v.id = static_cast<uint32_t>(id);
        }
        v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw; v.anim_state = 0;
        views2.push_back(v);
        });

    std::sort(views2.begin(), views2.end(), [](const EntityView& a, const EntityView& b) { return a.id < b.id; });
    uint64_t H_after = 1469598103934665603ull;
    for (const auto& v : views2) {
        H_after = mix_hash(H_after, v.id);
        H_after = mix_hash(H_after, v.px);
        H_after = mix_hash(H_after, v.py);
        H_after = mix_hash(H_after, v.pz);
        H_after = mix_hash(H_after, v.yaw);
        H_after = mix_hash(H_after, v.anim_state);
    }

    assert(H_after != H_before);

    std::cout << "RiftState (new) snapshot+hash test: OK\n";
    return 0;
#endif
}
