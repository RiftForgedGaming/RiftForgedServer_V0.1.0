#include "pch.h"
#include "include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
#include <cstring>
#include <algorithm>

namespace RFSnap {

    DeltaSnapshotBuilder::DeltaSnapshotBuilder() : last_baseline_tick_(UINT64_MAX) {}

    void DeltaSnapshotBuilder::configure(uint32_t baseline_ticks, float eps_pos, float eps_yaw) {
        baseline_ticks_ = baseline_ticks;
        eps_pos_ = eps_pos;
        eps_yaw_ = eps_yaw;
    }

    void DeltaSnapshotBuilder::reset() {
        buf_.clear();
        cache_.clear();
        last_alive_ids_.clear();
        last_baseline_tick_ = UINT64_MAX;
    }

    bool DeltaSnapshotBuilder::build(RF::RiftState& state, uint64_t tick, SnapshotStats* out_stats) {
        buf_.clear();
        SnapshotStats stats{};

        const bool force_baseline = (last_baseline_tick_ == UINT64_MAX) ||
            ((tick - last_baseline_tick_) >= baseline_ticks_);

        // 1. Collect currently alive entities (sorted by ID for predictable diffing)
        std::vector<uint32_t> current_ids;
        state.for_each_entity([&](RF::EntityID id) { current_ids.push_back(id.v); });
        std::sort(current_ids.begin(), current_ids.end());

        if (force_baseline) {
            pack_header(RFH_BASELINE, tick);
            append_u32((uint32_t)current_ids.size());

            for (uint32_t id : current_ids) {
                RF::Transform t{};
                state.get_transform(RF::EntityID{ id }, t);

                // Stub for animation state until Component is fully wired
                uint16_t anim = 0;

                pack_full_entity(id, t, anim);
                cache_[id] = { t, anim, true };
            }
            last_baseline_tick_ = tick;
            stats.frame_type = RFH_BASELINE;
            stats.baseline_entities = (uint32_t)current_ids.size();
        }
        else {
            pack_header(RFH_DELTA, tick);
            const size_t counts_offset = buf_.size();
            append_u32(0); // n_spawn
            append_u32(0); // n_update
            append_u32(0); // n_destroy

            uint32_t n_spawn = 0, n_update = 0, n_destroy = 0;

            // Simple diff against last_alive_ids_
            // DESTROYS
            for (uint32_t old_id : last_alive_ids_) {
                if (!std::binary_search(current_ids.begin(), current_ids.end(), old_id)) {
                    append_u32(old_id);
                    cache_[old_id].alive = false;
                    n_destroy++;
                }
            }

            // SPAWNS & UPDATES
            for (uint32_t id : current_ids) {
                RF::Transform t{};
                state.get_transform(RF::EntityID{ id }, t);
                uint16_t anim = 0;

                auto& entry = cache_[id];
                if (!entry.alive) {
                    pack_full_entity(id, t, anim);
                    entry = { t, anim, true };
                    n_spawn++;
                }
                else {
                    uint8_t mask = 0;
                    if (has_changed(t, entry.t)) mask |= 0x01;
                    if (anim != entry.anim_state) mask |= 0x02;

                    if (mask) {
                        pack_update_header(id, mask);
                        if (mask & 0x01) {
                            append_f32((float)t.px); append_f32((float)t.py);
                            append_f32((float)t.pz); append_f32((float)t.yaw);
                            entry.t = t;
                        }
                        if (mask & 0x02) {
                            append_u16(anim); append_u16(0); // pad
                            entry.anim_state = anim;
                        }
                        n_update++;
                    }
                }
            }

            // Patch counts back into buffer
            std::memcpy(&buf_[counts_offset], &n_spawn, 4);
            std::memcpy(&buf_[counts_offset + 4], &n_update, 4);
            std::memcpy(&buf_[counts_offset + 8], &n_destroy, 4);

            stats.frame_type = RFH_DELTA;
            stats.delta_spawns = n_spawn;
            stats.delta_updates = n_update;
            stats.delta_destroys = n_destroy;
        }

        last_alive_ids_ = current_ids;
        stats.frame_bytes = (uint32_t)buf_.size();
        if (out_stats) *out_stats = stats;
        return true;
    }

    void DeltaSnapshotBuilder::pack_header(uint8_t type, uint64_t tick) {
        buf_.push_back(type);
        buf_.push_back(1); // version
        append_u16(0);    // flags
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&tick);
        buf_.insert(buf_.end(), p, p + 8);
    }

    void DeltaSnapshotBuilder::pack_full_entity(uint32_t id, const RF::Transform& t, uint16_t anim) {
        append_u32(id);
        append_f32((float)t.px); append_f32((float)t.py);
        append_f32((float)t.pz); append_f32((float)t.yaw);
        append_u16(anim); append_u16(0);
    }

    void DeltaSnapshotBuilder::pack_update_header(uint32_t id, uint8_t mask) {
        append_u32(id);
        buf_.push_back(mask);
        buf_.push_back(0); // pad
        append_u16(0);    // pad
    }

    bool DeltaSnapshotBuilder::has_changed(const RF::Transform& a, const RF::Transform& b) const {
        return (std::abs(a.px - b.px) > eps_pos_) || (std::abs(a.py - b.py) > eps_pos_) ||
            (std::abs(a.pz - b.pz) > eps_pos_) || (std::abs(a.yaw - b.yaw) > eps_yaw_);
    }

    void DeltaSnapshotBuilder::append_u16(uint16_t v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        buf_.insert(buf_.end(), p, p + 2);
    }
    void DeltaSnapshotBuilder::append_u32(uint32_t v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        buf_.insert(buf_.end(), p, p + 4);
    }
    void DeltaSnapshotBuilder::append_f32(float v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        buf_.insert(buf_.end(), p, p + 4);
    }

}