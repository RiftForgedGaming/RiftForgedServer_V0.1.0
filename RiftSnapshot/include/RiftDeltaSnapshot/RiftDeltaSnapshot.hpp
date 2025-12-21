// =========================== RiftDeltaSnapshot.hpp ===========================
#pragma once
#include <cstdint>
#include <vector>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "include/RiftState/RiftState.hpp"

namespace RFSnap {

    // Wire types (v1)
    enum : uint8_t { RFH_BASELINE = 0x01, RFH_DELTA = 0x02 };

    struct SnapshotStats {
        uint32_t frame_bytes = 0;
        uint32_t frame_type = 0; // 1=baseline, 2=delta
        uint32_t baseline_entities = 0;
        uint32_t delta_spawns = 0;
        uint32_t delta_updates = 0;
        uint32_t delta_destroys = 0;
    };

    // Baseline + delta snapshot builder (deterministic, single-threaded)
    class DeltaSnapshotBuilder {
    public:
        DeltaSnapshotBuilder() : last_baseline_tick_(UINT64_MAX) {} // force baseline on first build

        void reserve(size_t bytes) { buf_.reserve(bytes); }

        // baseline_ticks: how many ticks between forced baselines (>=1)
        // eps_pos/yaw: change thresholds for Transform vs cache
        void configure(uint32_t baseline_ticks, float eps_pos, float eps_yaw) {
            baseline_ticks_ = (baseline_ticks == 0 ? 1u : baseline_ticks);
            eps_pos_ = (eps_pos > 0 ? eps_pos : 1e-3f);
            eps_yaw_ = (eps_yaw > 0 ? eps_yaw : 1e-3f);
        }

        void force_baseline_next() { last_baseline_tick_ = UINT64_MAX; }

        void reset() {
            buf_.clear();
            cache_.clear();
            alive_last_.clear();
            last_baseline_tick_ = UINT64_MAX;
        }

        bool build(const RFS::State& state, uint64_t tick, uint64_t /*last_snapshot_tick_unused*/, SnapshotStats* out_stats) {
            SnapshotStats stats{};
            buf_.clear();

            const bool force_baseline =
                (last_baseline_tick_ == UINT64_MAX) ||
                ((tick - last_baseline_tick_) >= baseline_ticks_);

            // Gather current alive ids in ascending order
            std::vector<uint32_t> alive_now;
            alive_now.reserve(state.alive_count());
            state.enumerate_views([&](uint32_t id, const RFS::Transform&, const RFS::Anim&) {
                alive_now.push_back(id);
                return true;
                });

            if (force_baseline) {
                pack_header(RFH_BASELINE, tick);
                const uint32_t count = static_cast<uint32_t>(alive_now.size());
                append_u32(count);

                // In a single pass, pack entity data and warm the cache for the next delta frame.
                state.enumerate_views([&](uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
                    pack_full_entity(id, t, a);
                    ensure_cache(id);
                    cache_[id] = { true, t, a }; // Set cache to current state
                    return true;
                    });

                last_baseline_tick_ = tick;
                stats.frame_type = RFH_BASELINE;
                stats.baseline_entities = count;
            }
            else {
                // ---- DELTA ----
                // Build a delta frame by comparing the last known state (alive_last_) with the current state (alive_now).
                pack_header(RFH_DELTA, tick);
                const size_t counts_pos = buf_.size();
                append_u32(0); // placeholder for n_spawns
                append_u32(0); // placeholder for n_updates
                append_u32(0); // placeholder for n_destroys

                uint32_t n_spawns = 0, n_updates = 0, n_destroys = 0;

                // Use a single-pass, two-pointer algorithm to efficiently find all differences.
                size_t i_last = 0; // pointer for alive_last_
                size_t i_now = 0;  // pointer for alive_now

                while (i_last < alive_last_.size() || i_now < alive_now.size()) {
                    bool is_destroy = (i_now >= alive_now.size()) || (i_last < alive_last_.size() && alive_last_[i_last] < alive_now[i_now]);
                    bool is_spawn = (i_last >= alive_last_.size()) || (i_now < alive_now.size() && alive_now[i_now] < alive_last_[i_last]);

                    if (is_destroy) {
                        // DESTROY: ID exists in last frame's list but not the current one.
                        const uint32_t id = alive_last_[i_last];
                        append_u32(id);
                        ++n_destroys;
                        if (id < cache_.size()) cache_[id].alive = false;
                        ++i_last;
                    }
                    else if (is_spawn) {
                        // SPAWN: ID exists in the current list but not the last one.
                        const uint32_t id = alive_now[i_now];
                        RFS::Transform t; RFS::Anim a;
                        if (state.try_get(id, &t, &a)) {
                            pack_full_entity(id, t, a);
                            ++n_spawns;
                            ensure_cache(id);
                            cache_[id] = { true, t, a };
                        }
                        ++i_now;
                    }
                    else {
                        // UPDATE: ID exists in both lists. Check if its state has changed.
                        const uint32_t id = alive_now[i_now];
                        RFS::Transform t; RFS::Anim a;
                        if (state.try_get(id, &t, &a)) {
                            ensure_cache(id);
                            Cache& c = cache_[id];
                            uint8_t mask = 0;
                            if (t_changed(t, c.t, eps_pos_, eps_yaw_)) mask |= 0x01;
                            if (a.state != c.a.state)                   mask |= 0x02;

                            if (mask) {
                                pack_update_header(id, mask);
                                if (mask & 0x01) { append_f32(t.px); append_f32(t.py); append_f32(t.pz); append_f32(t.yaw); c.t = t; }
                                if (mask & 0x02) { append_u16(a.state); append_u16(0u); c.a = a; }
                                ++n_updates;
                            }
                        }
                        ++i_last;
                        ++i_now;
                    }
                }

                // Patch the final counts into the reserved space in the header.
                std::memcpy(&buf_[counts_pos + 0], &n_spawns, sizeof(uint32_t));
                std::memcpy(&buf_[counts_pos + 4], &n_updates, sizeof(uint32_t));
                std::memcpy(&buf_[counts_pos + 8], &n_destroys, sizeof(uint32_t));

                stats.frame_type = RFH_DELTA;
                stats.delta_spawns = n_spawns;
                stats.delta_updates = n_updates;
                stats.delta_destroys = n_destroys;
            }

            // Roll the alive list forward for the next frame's comparison.
            alive_last_.swap(alive_now);

            stats.frame_bytes = static_cast<uint32_t>(buf_.size());
            if (out_stats) *out_stats = stats;
            return true;
        }

        const std::vector<uint8_t>& frame() const { return buf_; }

    private:
        struct Cache {
            bool alive = false;
            RFS::Transform t{};
            RFS::Anim a{};
        };

        // ---- buffer helpers ----
        inline void append_u8(uint8_t  v) { buf_.push_back(v); }
        inline void append_u16(uint16_t v) { append_pod(v); }
        inline void append_u32(uint32_t v) { append_pod(v); }
        inline void append_u64(uint64_t v) { append_pod(v); }
        inline void append_f32(float v) { append_pod(v); }

        template<class T>
        inline void append_pod(const T& v) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
            buf_.insert(buf_.end(), p, p + sizeof(T));
        }

        inline void pack_header(uint8_t type, uint64_t tick) {
            append_u8(type);
            append_u8(1);        // version
            append_u16(0u);      // flags
            append_u64(tick);
        }

        inline void pack_full_entity(uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
            append_u32(id);
            append_f32(t.px); append_f32(t.py); append_f32(t.pz); append_f32(t.yaw);
            append_u16(a.state); append_u16(0u); // pad
        }

        inline void pack_update_header(uint32_t id, uint8_t mask) {
            append_u32(id); append_u8(mask); append_u8(0u); append_u16(0u);
        }

        static inline bool t_changed(const RFS::Transform& a, const RFS::Transform& b,
            float eps_pos, float eps_yaw) {
            return (std::fabs(a.px - b.px) > eps_pos) ||
                (std::fabs(a.py - b.py) > eps_pos) ||
                (std::fabs(a.pz - b.pz) > eps_pos) ||
                (std::fabs(a.yaw - b.yaw) > eps_yaw);
        }

        inline void ensure_cache(uint32_t id) {
            if (id >= cache_.size()) cache_.resize(static_cast<size_t>(id) + 1);
        }

    private:
        std::vector<uint8_t>  buf_{};
        std::vector<Cache>    cache_{};       // indexed by EntityId
        std::vector<uint32_t> alive_last_{};  // previous tick alive ids (ascending)

        // cadence / thresholds
        uint64_t last_baseline_tick_ = UINT64_MAX;
        uint32_t baseline_ticks_ = 120; // ~1s at 120 Hz by default
        float    eps_pos_ = 1e-3f;
        float    eps_yaw_ = 1e-3f;
    };

} // namespace RFSnap