// =========================== RiftState.hpp (refactored) ===========================
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <functional>

namespace RFS {

    // Minimal deterministic authoritative state model.
    // Stable iteration order (creation order / ascending Entity ID).
    // O(1) ID lookups via internal ID->slot index.

    struct Transform {
        float px{ 0 }, py{ 0 }, pz{ 0 };
        float yaw{ 0 };
    };

    struct Anim {
        uint16_t state{ 0 };
    };

    struct Entity {
        uint32_t id{ 0 };
        bool     alive{ false };
        Transform xform{}; // always present
        Anim      anim{};  // always present
    };

    class State {
    public:
        State() = default;

        // Capacity / lifecycle
        void     reserve(size_t n);
        void     clear();

        // Entities
        // Monotonic IDs; stable creation-order iteration.
        uint32_t create();
        bool     destroy(uint32_t id);

        // Mutators (return false if entity missing/dead)
        bool set_transform(uint32_t id, const Transform& t);
        bool set_anim(uint32_t id, const Anim& a);

        // Access
        size_t  alive_count() const { return alive_count_; }

        // Fast access by ID (any out ptr may be nullptr to skip)
        bool try_get(uint32_t id, Transform* out_t, Anim* out_a) const;

        // Deterministic enumeration (creation order / ascending id)
        // fn(id, xform, anim) → return false to stop early
        bool enumerate_views(const std::function<bool(uint32_t, const Transform&, const Anim&)>& fn) const;

        // Canonical FNV-1a-64 hash over (id,px,py,pz,yaw,anim.state) for all alive entities in order
        uint64_t state_hash() const;

    private:
        // ===== Storage =====
        std::vector<Entity>   ents_;           // creation-order storage (AoS)
        std::vector<uint32_t> index_;          // ID -> slot index (NO_SLOT if unknown)
        uint32_t              next_id_ = 1;    // ID 0 unused
        size_t                alive_count_ = 0;

        // Sentinel for missing IDs in index_
        static constexpr uint32_t NO_SLOT = 0xFFFFFFFFu;

        // Helpers
        inline bool slot_for(uint32_t id, uint32_t& out_slot) const {
            if (id >= index_.size()) return false;
            uint32_t s = index_[id];
            if (s == NO_SLOT) return false;
            out_slot = s;
            return true;
        }

        inline void ensure_index_capacity_for(uint32_t id) {
            if (index_.empty()) index_.resize(1, NO_SLOT); // index_[0] unused; keep as NO_SLOT
            if (id >= index_.size()) index_.resize(static_cast<size_t>(id) + 1, NO_SLOT);
        }
    };

} // namespace RFS
