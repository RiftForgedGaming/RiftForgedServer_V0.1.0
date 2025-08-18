#pragma once
// RiftSnapshot.hpp — Header-only snapshot builder for RiftForged
// Depends on: RiftState (authoritative model), RiftHandler (RFH v1)
// Purpose: deterministically extract view-state from RFS::State, encode RFH payload,
//          and (optionally) pack an RFH frame for transport via RiftNet.

#include <cstdint>
#include <vector>
#include <cassert>

#include "RiftState.hpp"
#include "rfh_public.hpp"

namespace RFSnap {

    struct SnapshotStats {
        uint32_t entities = 0;
        uint32_t payload_bytes = 0;
        uint32_t frame_bytes = 0;
    };

    class SnapshotBuilder {
    public:
        void reserve(size_t max_entities) {
            tmp_views_.reserve(max_entities);
            payload_.reserve(18u + static_cast<uint32_t>(max_entities) * 22u); // matches RFH row size
            frame_.reserve(11u + 18u + static_cast<uint32_t>(max_entities) * 22u);
        }

        // Build full snapshot payload + frame from authoritative state.
        // Returns true on success; fills stats if provided.
        bool build(const RFS::State& state,
            uint64_t tick,
            uint64_t baseline_tick,
            SnapshotStats* stats_out = nullptr)
        {
            // Extract deterministic views (ascending entity id)
            tmp_views_.clear();
            tmp_views_.shrink_to_fit(); // ensure no stale pointers are kept elsewhere
            (void)state.enumerate_views([&](uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
                RFH::EntityView v{}; v.id = id; v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw; v.anim_state = a.state;
                tmp_views_.push_back(v); return true; });

            if (tmp_views_.size() > RFH::MAX_ENTITIES_PER_SNAPSHOT) {
                // Hard cap per schema; truncate tail (highest IDs) to keep determinism.
                tmp_views_.resize(RFH::MAX_ENTITIES_PER_SNAPSHOT);
            }

            RFH::S2C_Snapshot_Header hdr{ tick, baseline_tick, static_cast<uint16_t>(tmp_views_.size()) };

            const uint32_t need = 18u + static_cast<uint32_t>(tmp_views_.size()) * 22u;
            payload_.assign(need, 0);
            uint32_t payload_len = 0;
            auto st = RFH::encode_s2c_snapshot(hdr, tmp_views_.data(), hdr.entity_count,
                payload_.data(), static_cast<uint32_t>(payload_.size()), &payload_len);
            if (st != RFH::Status::OK) return false;
            payload_.resize(payload_len);

            // Pack frame (uncompressed; Net layer may compress/encrypt)
            frame_.assign(11u + payload_len, 0);
            uint32_t frame_len = 0;
            st = RFH::rfh_pack_frame(RFH::MsgId::S2C_SNAPSHOT,
                payload_.data(), payload_len,
                frame_.data(), static_cast<uint32_t>(frame_.size()), &frame_len);
            if (st != RFH::Status::OK) return false;
            frame_.resize(frame_len);

            if (stats_out) {
                stats_out->entities = hdr.entity_count;
                stats_out->payload_bytes = payload_len;
                stats_out->frame_bytes = frame_len;
            }
            return true;
        }

        // Accessors to the last-built buffers
        const std::vector<uint8_t>& payload() const { return payload_; }
        const std::vector<uint8_t>& frame()   const { return frame_; }

    private:
        std::vector<RFH::EntityView> tmp_views_{}; // transient per-build buffer
        std::vector<uint8_t>         payload_{};
        std::vector<uint8_t>         frame_{};
    };

} // namespace RFSnap
