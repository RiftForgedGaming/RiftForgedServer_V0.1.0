#pragma once
#include <cstdint>
#include <vector>
#include <unordered_map>
#include "include/RiftState/RiftState.hpp"

namespace RFSnap {

    enum : uint8_t { RFH_BASELINE = 0x01, RFH_DELTA = 0x02 };

    struct SnapshotStats {
        uint32_t frame_bytes = 0;
        uint32_t frame_type = 0;
        uint32_t baseline_entities = 0;
        uint32_t delta_spawns = 0;
        uint32_t delta_updates = 0;
        uint32_t delta_destroys = 0;
    };

    class DeltaSnapshotBuilder {
    public:
        DeltaSnapshotBuilder();

        void reserve(size_t bytes) { buf_.reserve(bytes); }
        void configure(uint32_t baseline_ticks, float eps_pos, float eps_yaw);
        void force_baseline_next() { last_baseline_tick_ = UINT64_MAX; }
        void reset();

        // High-level entry point for RiftSyncServer
        bool build(RF::RiftState& state, uint64_t tick, SnapshotStats* out_stats);

        const std::vector<uint8_t>& frame() const { return buf_; }

    private:
        struct CacheEntry {
            RF::Transform t{};
            uint16_t anim_state{ 0 };
            bool alive{ false };
        };

        void pack_header(uint8_t type, uint64_t tick);
        void pack_full_entity(uint32_t id, const RF::Transform& t, uint16_t anim);
        void pack_update_header(uint32_t id, uint8_t mask);

        bool has_changed(const RF::Transform& a, const RF::Transform& b) const;

        void append_u16(uint16_t v);
        void append_u32(uint32_t v);
        void append_f32(float v);

    private:
        std::vector<uint8_t> buf_;
        std::unordered_map<uint32_t, CacheEntry> cache_;
        std::vector<uint32_t> last_alive_ids_; // Sorted for diffing

        uint64_t last_baseline_tick_ = UINT64_MAX;
        uint32_t baseline_ticks_ = 120;
        float eps_pos_ = 0.001f;
        float eps_yaw_ = 0.001f;
    };
}