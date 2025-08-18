// =========================== RiftState.cpp (refactored) ===========================
#include "pch.h"
#include "../../include/RiftState/RiftState.hpp"
#include <algorithm>
#include <cstring>
#include <cstdint>

namespace RFS {

    // ---------- FNV1a helpers (unchanged hashing semantics) ----------
    static inline void fnv1a_add_bytes(uint64_t& h, const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    }

    template<typename T>
    static inline void fnv1a_add(uint64_t& h, const T& v) { fnv1a_add_bytes(h, &v, sizeof(T)); }

    // ---------- Capacity / lifecycle ----------
    void State::reserve(size_t n) {
        ents_.reserve(n);
        // Optional: reserve index for expected future IDs; conservative by default
        if (index_.empty()) index_.resize(1, NO_SLOT); // keep id=0 unused
        index_.reserve(index_.size() + n + 1);
    }

    void State::clear() {
        ents_.clear();
        index_.clear();
        next_id_ = 1;
        alive_count_ = 0;
    }

    // ---------- Create / Destroy ----------
    uint32_t State::create() {
        const uint32_t id = next_id_++;
        const uint32_t slot = static_cast<uint32_t>(ents_.size());

        Entity e; e.id = id; e.alive = true; // xform/anim default-initialized
        ents_.push_back(e); // append preserves creation order (ascending id)

        ensure_index_capacity_for(id);
        index_[id] = slot;
        ++alive_count_;
        return id;
    }

    bool State::destroy(uint32_t id) {
        uint32_t slot;
        if (!slot_for(id, slot)) return false;
        Entity& e = ents_[slot];
        if (!e.alive) return false;
        e.alive = false;
        // Keep index_[id] pointing at slot; lookups must still check alive
        if (alive_count_ > 0) --alive_count_;
        return true;
    }

    // ---------- Mutators (O(1) by id) ----------
    bool State::set_transform(uint32_t id, const Transform& t) {
        uint32_t slot;
        if (!slot_for(id, slot)) return false;
        Entity& e = ents_[slot];
        if (!e.alive) return false;
        e.xform = t;
        return true;
    }

    bool State::set_anim(uint32_t id, const Anim& a) {
        uint32_t slot;
        if (!slot_for(id, slot)) return false;
        Entity& e = ents_[slot];
        if (!e.alive) return false;
        e.anim = a;
        return true;
    }

    // ---------- Access ----------
    bool State::try_get(uint32_t id, Transform* out_t, Anim* out_a) const {
        uint32_t slot;
        if (!slot_for(id, slot)) return false;
        const Entity& e = ents_[slot];
        if (!e.alive) return false;
        if (out_t) *out_t = e.xform;
        if (out_a) *out_a = e.anim;
        return true;
    }

    // ---------- Enumeration (deterministic creation-order) ----------
    bool State::enumerate_views(const std::function<bool(uint32_t, const Transform&, const Anim&)>& fn) const {
        for (const auto& e : ents_) if (e.alive) { if (!fn(e.id, e.xform, e.anim)) return false; }
        return true;
    }

    // ---------- Hashing (unchanged order/fields) ----------
    uint64_t State::state_hash() const {
        uint64_t h = 1469598103934665603ull; // FNV1a-64 offset basis
        for (const auto& e : ents_) if (e.alive) {
            fnv1a_add(h, e.id);
            fnv1a_add(h, e.xform.px); fnv1a_add(h, e.xform.py); fnv1a_add(h, e.xform.pz);
            fnv1a_add(h, e.xform.yaw);
            fnv1a_add(h, e.anim.state);
        }
        return h;
    }

} // namespace RFS
