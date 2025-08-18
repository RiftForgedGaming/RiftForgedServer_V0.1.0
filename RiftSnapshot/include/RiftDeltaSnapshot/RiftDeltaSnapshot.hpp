// =========================== RiftDeltaSnapshot.hpp ===========================
#pragma once
#include <cstdint>
#include <vector>
#include <cstring>
#include <cmath>
#include "RiftState.hpp"

namespace RFSnap {

    // Frame types (wire contract v1)
    enum : uint8_t { RFH_BASELINE = 0x01, RFH_DELTA = 0x02 };

    struct SnapshotStats {
        uint32_t frame_bytes = 0;
        uint32_t frame_type = 0; // 1=baseline, 2=delta
        uint32_t baseline_entities = 0;
        uint32_t delta_spawns = 0;
        uint32_t delta_updates = 0;
        uint32_t delta_destroys = 0;
    };

    // Delta-capable snapshot builder. Deterministic, single-threaded.
    // - Baseline: full state in creation order (alive only)
    // - Delta: spawns, per-entity updates (mask: Transform/Anim), destroys
    // - Ordering: baselines in creation order; delta sections each in ascending EntityId
    class DeltaSnapshotBuilder {
    public:
        void reserve(size_t bytes) { buf_.reserve(bytes); }

        // Configure cadence & epsilons. baseline_ticks is derived from seconds via (secs * 1e6 / dt_us).
        void configure(uint32_t baseline_ticks, float eps_pos, float eps_yaw) {
            baseline_ticks_ = (baseline_ticks == 0 ? 1u : baseline_ticks);
            eps_pos_ = (eps_pos > 0 ? eps_pos : 1e-3f);
            eps_yaw_ = (eps_yaw > 0 ? eps_yaw : 1e-3f);
        }

        // Build snapshot for tick. last_snapshot_tick is ignored (builder tracks its own baseline cadence).
        bool build(const RFS::State& state, uint64_t tick, uint64_t /*last_snapshot_tick_unused*/, SnapshotStats* out_stats);

        const std::vector<uint8_t>& frame() const { return buf_; }

    private:
        struct Cache {
            bool alive = false;
            RFS::Transform t{};
            RFS::Anim a{};
        };

        // ---- helpers ----
        template <class T>
        inline void append_pod(const T& v) { const uint8_t* p = reinterpret_cast<const uint8_t*>(&v); buf_.insert(buf_.end(), p, p + sizeof(T)); }
        inline void append_u8(uint8_t  v) { buf_.push_back(v); }
        inline void append_u16(uint16_t v) { append_pod(v); }
        inline void append_u32(uint32_t v) { append_pod(v); }
        inline void append_u64(uint64_t v) { append_pod(v); }
        inline void append_f32(float v) { append_pod(v); }

        // pack entity sections
        inline void pack_full_entity(uint32_t id, const RFS::Transform& t, const RFS::Anim& a) {
            append_u32(id);
            append_f32(t.px); append_f32(t.py); append_f32(t.pz); append_f32(t.yaw);
            append_u16(a.state); append_u16(0u); // pad to 4-byte align
        }

        inline void pack_update_header(uint32_t id, uint8_t mask) { append_u32(id); append_u8(mask); append_u8(0); append_u16(0); }

        static inline bool t_changed(const RFS::Transform& a, const RFS::Transform& b, float eps_pos, float eps_yaw) {
            const float dx = std::fabs(a.px - b.px);
            const float dy = std::fabs(a.py - b.py);
            const float dz = std::fabs(a.pz - b.pz);
            const float dyaw = std::fabs(a.yaw - b.yaw);
            return (dx > eps_pos) || (dy > eps_pos) || (dz > eps_pos) || (dyaw > eps_yaw);
        }

        // ensure cache can address id
        inline void ensure_cache(uint32_t id) {
            if (id >= cache_.size()) cache_.resize(static_cast<size_t>(id) + 1);
        }

    private:
        std::vector<uint8_t> buf_{};
        std::vector<Cache>   cache_{};             // indexed by EntityId (monotonic, no reuse)
        std::vector<uint32_t> alive_last_{};       // previous-tick alive ids (ascending)
        uint64_t last_baseline_tick_ = UINT64_MAX; // force baseline on first call

        uint32_t baseline_ticks_ = 120; // default ~1.0s at 120 Hz
        float    eps_pos_ = 1e-3f;
        float    eps_yaw_ = 1e-3f;
    };

} // namespace RFSnap
