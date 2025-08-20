#include "pch.h"
//#include "../../include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
//#include <algorithm>
//
//namespace RFSnap {
//
//    // header: [u8 type][u8 version=1][u16 flags=0][u64 tick]
//    static inline void pack_header(std::vector<uint8_t>& buf, uint8_t type, uint64_t tick) {
//        buf.push_back(type);
//        buf.push_back(1); // version
//        uint16_t flags = 0; const uint8_t* p = reinterpret_cast<const uint8_t*>(&flags);
//        buf.insert(buf.end(), p, p + sizeof(flags));
//        const uint8_t* t = reinterpret_cast<const uint8_t*>(&tick);
//        buf.insert(buf.end(), t, t + sizeof(tick));
//    }
//
//    bool DeltaSnapshotBuilder::build(const RFS::State& state, uint64_t tick, uint64_t /*last_snapshot_tick_unused*/, SnapshotStats* out_stats) {
//        SnapshotStats stats{};
//        buf_.clear();
//
//        const bool force_baseline = (last_baseline_tick_ == UINT64_MAX) || ((tick - last_baseline_tick_) >= baseline_ticks_);
//
//        // Gather current alive ids (ascending via enumerate)
//        std::vector<uint32_t> alive_now; alive_now.reserve(state.alive_count());
//        state.enumerate_views([&](uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
//            alive_now.push_back(id);
//            ensure_cache(id);
//            if (force_baseline) {
//                // update cache immediately during baseline
//                cache_[id].alive = true; cache_[id].t = t; cache_[id].a = a;
//            }
//            return true;
//            });
//
//        if (force_baseline) {
//            // ----- BASELINE -----
//            pack_header(buf_, RFH_BASELINE, tick);
//            const uint32_t count = static_cast<uint32_t>(alive_now.size());
//            append_u32(count);
//
//            // Need component values: enumerate again to pack in creation order
//            state.enumerate_views([&](uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
//                pack_full_entity(id, t, a);
//                return true;
//                });
//
//            // Update last alive list and tick
//            alive_last_ = alive_now;
//            last_baseline_tick_ = tick;
//
//            stats.frame_type = RFH_BASELINE;
//            stats.baseline_entities = count;
//            stats.frame_bytes = static_cast<uint32_t>(buf_.size());
//            if (out_stats) *out_stats = stats;
//            return true;
//        }
//
//        // ----- DELTA -----
//        // We need comparisons vs cache_ and spawn/destroy detection.
//        pack_header(buf_, RFH_DELTA, tick);
//        // placeholders for counts
//        const size_t counts_pos = buf_.size();
//        append_u32(0); // spawns
//        append_u32(0); // updates
//        append_u32(0); // destroys
//
//        uint32_t n_spawns = 0, n_updates = 0, n_destroys = 0;
//
//        // Iterate alive_now in ascending id and process spawns/updates
//        state.enumerate_views([&](uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
//            ensure_cache(id);
//            Cache& c = cache_[id];
//            const bool was_alive = c.alive;
//            if (!was_alive) {
//                // SPAWN
//                pack_full_entity(id, t, a);
//                ++n_spawns;
//                c.alive = true; c.t = t; c.a = a;
//            }
//            else {
//                // UPDATE?
//                uint8_t mask = 0;
//                if (t_changed(t, c.t, eps_pos_, eps_yaw_)) mask |= 0x01; // Transform
//                if (a.state != c.a.state)               mask |= 0x02; // Anim
//                if (mask) {
//                    pack_update_header(id, mask);
//                    if (mask & 0x01) { append_f32(t.px); append_f32(t.py); append_f32(t.pz); append_f32(t.yaw); }
//                    if (mask & 0x02) { append_u16(a.state); append_u16(0u); }
//                    ++n_updates;
//                    // update cache
//                    if (mask & 0x01) c.t = t; if (mask & 0x02) c.a = a;
//                }
//            }
//            return true;
//            });
//
//        // DESTROYS: set-diff (alive_last_ minus alive_now), both ascending
//        size_t i_now = 0, i_last = 0;
//        while (i_last < alive_last_.size()) {
//            const uint32_t id_last = alive_last_[i_last];
//            while (i_now < alive_now.size() && alive_now[i_now] < id_last) ++i_now;
//            const bool still_alive = (i_now < alive_now.size()) && (alive_now[i_now] == id_last);
//            if (!still_alive) {
//                // destroy record: id only
//                append_u32(id_last);
//                ++n_destroys;
//                // update cache
//                if (id_last < cache_.size()) cache_[id_last].alive = false;
//            }
//            ++i_last;
//        }
//
//        // write back counts
//        std::memcpy(&buf_[counts_pos + 0], &n_spawns, sizeof(uint32_t));
//        std::memcpy(&buf_[counts_pos + 4], &n_updates, sizeof(uint32_t));
//        std::memcpy(&buf_[counts_pos + 8], &n_destroys, sizeof(uint32_t));
//
//        // roll last alive list
//        alive_last_.swap(alive_now);
//
//        stats.frame_type = RFH_DELTA;
//        stats.delta_spawns = n_spawns;
//        stats.delta_updates = n_updates;
//        stats.delta_destroys = n_destroys;
//        stats.frame_bytes = static_cast<uint32_t>(buf_.size());
//        if (out_stats) *out_stats = stats;
//        return true;
//    }
//
//} // namespace RFSnap
