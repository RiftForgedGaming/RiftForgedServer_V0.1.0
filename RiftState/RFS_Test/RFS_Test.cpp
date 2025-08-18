// =========================== RFS_Test.cpp (Console App) ===========================
// Build as a Console App, add Project References to: RiftState, RiftHandler (for encoding)
#include <cassert>
#include <iostream>
#include <vector>
#include "RiftState.hpp"
#include "rfh_public.hpp" // from RiftHandler

using namespace RFS;
using namespace RFH;

int main(){
    State s; s.reserve(128);

    // Create and populate some entities
    const int N = 64;
    std::vector<uint32_t> ids; ids.reserve(N);
    for (int i=0;i<N;++i){
        uint32_t id = s.create(); ids.push_back(id);
        Transform t{ float(i)*0.1f, -float(i)*0.05f, 1.0f + i*0.01f, float(i)*0.02f };
        Anim a{ uint16_t(i % 7) };
        bool ok1 = s.set_transform(id, t);
        bool ok2 = s.set_anim(id, a);
        assert(ok1 && ok2);
    }

    // Build canonical EntityView array
    std::vector<EntityView> views; views.reserve(N);
    s.enumerate_views([&](uint32_t id, const Transform& t, const Anim& a){
        EntityView v{}; v.id = id; v.px=t.px; v.py=t.py; v.pz=t.pz; v.yaw=t.yaw; v.anim_state=a.state; views.push_back(v); return true; });

    // Encode snapshot via RFH and decode back
    S2C_Snapshot_Header hdr{ 777u, 700u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size()*22u);
    uint32_t pay_len=0; auto st = encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(), payload.data(), (uint32_t)payload.size(), &pay_len);
    assert(st==Status::OK);

    std::vector<uint8_t> frame(11u + pay_len); uint32_t frame_len=0; assert(rfh_pack_frame(MsgId::S2C_SNAPSHOT, payload.data(), pay_len, frame.data(), (uint32_t)frame.size(), &frame_len)==Status::OK);

    MsgId id; const uint8_t* out_payload=nullptr; uint32_t out_len=0; assert(rfh_unpack_frame(frame.data(), frame_len, &id, &out_payload, &out_len)==Status::OK && id==MsgId::S2C_SNAPSHOT);

    S2C_Snapshot_Header back_hdr{}; std::vector<EntityView> back(views.size()); assert(decode_s2c_snapshot(out_payload, out_len, &back_hdr, back.data(), (uint16_t)back.size())==Status::OK);

    // Verify round-trip and state hash invariance
    assert(back_hdr.entity_count == views.size());
    for (size_t i=0;i<views.size();++i){
        assert(back[i].id==views[i].id);
        assert(back[i].px==views[i].px && back[i].py==views[i].py && back[i].pz==views[i].pz);
        assert(back[i].yaw==views[i].yaw && back[i].anim_state==views[i].anim_state);
    }

    const uint64_t hash_before = s.state_hash();

    // (Optional) destroy a couple, ensure hash changes
    s.destroy(ids[3]); s.destroy(ids[7]);
    const uint64_t hash_after = s.state_hash();
    assert(hash_after != hash_before);

    std::cout << "RiftState snapshot+hash test: OK\n";
    return 0;
}
