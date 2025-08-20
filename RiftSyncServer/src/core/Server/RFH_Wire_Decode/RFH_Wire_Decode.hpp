// rfh_wire_decode.hpp — Client mirror + baseline/delta decoder (single‑header)
// Drop into a tiny client to validate RiftNet end‑to‑end. No external deps.
// Compatible with your current float‑packed wire (baseline≈24,592 B @1024 ents; delta≈48 B).
// If you later enable Q16 packing, see the RIFT_WIRE_Q16 branch below.
#pragma once
#include <cstdint>
#include <vector>
#include <cstring>
#include <cmath>

// --- Wire constants (must match server) ---
namespace RFHWire { enum : uint8_t { RFH_BASELINE = 0x01, RFH_DELTA = 0x02 }; }

#ifndef RIFT_WIRE_Q16
#define RIFT_WIRE_Q16 0 // Your current build uses floats on the wire
#endif
#ifndef RIFT_Q16_POS_SCALE
#define RIFT_Q16_POS_SCALE 1000.0f
#endif
#ifndef RIFT_Q16_YAW_SCALE
#define RIFT_Q16_YAW_SCALE 1000.0f
#endif

struct RFH_T { float px{ 0 }, py{ 0 }, pz{ 0 }, yaw{ 0 }; };
struct RFH_A { uint16_t state{ 0 }; };



// Simple client‑side mirror (id‑indexed). IDs are monotonic, no reuse assumed.
class RFHClientMirror {
public:
    void clear() { ents_.clear(); alive_.clear(); }

    bool alive(uint32_t id) const { return id < alive_.size() ? alive_[id] : false; }

    void ensure(uint32_t id) {
        if (id >= ents_.size()) { ents_.resize(id + 1); alive_.resize(id + 1, false); }
    }

    void spawn(uint32_t id, const RFH_T& t, const RFH_A& a) {
        ensure(id); alive_[id] = true; ents_[id].t = t; ents_[id].a = a;
    }
    void update_t(uint32_t id, const RFH_T& t) { if (id < ents_.size() && alive_[id]) ents_[id].t = t; }
    void update_a(uint32_t id, const RFH_A& a) { if (id < ents_.size() && alive_[id]) ents_[id].a = a; }
    void destroy(uint32_t id) { if (id < alive_.size()) alive_[id] = false; }

    // Canonical FNV‑1a‑64 over alive entities in ascending id (matches server)
    uint64_t state_hash() const {
        uint64_t h = 1469598103934665603ull; // FNV1a offset
        auto add = [&](const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } };
        for (uint32_t id = 0; id < ents_.size(); ++id) if (alive_[id]) {
            add(&id, sizeof(id));
            const RFH_T& t = ents_[id].t; const RFH_A& a = ents_[id].a;
            add(&t.px, sizeof(float)); add(&t.py, sizeof(float)); add(&t.pz, sizeof(float)); add(&t.yaw, sizeof(float));
            add(&a.state, sizeof(uint16_t));
        }
        return h;
    }
    template<class F>
    void enumerate(F&& f) const {
        for (uint32_t id = 0; id < ents_.size(); ++id) {
            if (id < alive_.size() && alive_[id]) {
                if (!std::forward<F>(f)(id, ents_[id].t, ents_[id].a)) return;
            }
        }
    }
private:
    struct E { RFH_T t{}; RFH_A a{}; };
    std::vector<E> ents_{};
    std::vector<uint8_t> alive_{}; // bool but packed as bytes
};

// ---- Byte reader with bounds checks ----
class RFHReader {
public:
    RFHReader(const uint8_t* d, size_t n) : p(d), end(d + n) {}
    bool ok(size_t n = 0) const { return p + n <= end; }
    size_t remaining() const { return (size_t)(end - p); }

    bool u8(uint8_t& v) { if (!ok(1))return false; v = *p++; return true; }
    bool u16(uint16_t& v) { if (!ok(2))return false; std::memcpy(&v, p, 2); p += 2; return true; }
    bool u32(uint32_t& v) { if (!ok(4))return false; std::memcpy(&v, p, 4); p += 4; return true; }
    bool u64(uint64_t& v) { if (!ok(8))return false; std::memcpy(&v, p, 8); p += 8; return true; }
    bool f32(float& v) { if (!ok(4))return false; std::memcpy(&v, p, 4); p += 4; return true; }
    bool i16(int16_t& v) { if (!ok(2))return false; std::memcpy(&v, p, 2); p += 2; return true; }

    const uint8_t* cur() const { return p; }

private:
    const uint8_t* p; const uint8_t* end;
};

// Apply one snapshot frame. Returns false on parse error; tick_out is filled from header.
// NOTE: This assumes reliable, in‑order delivery (good for bring‑up). If you drop deltas,
// a later baseline re‑syncs the mirror.
inline bool RFH_apply_frame(RFHClientMirror& mirror, const uint8_t* data, size_t bytes, uint64_t& tick_out) {
    using namespace RFHWire;
    RFHReader r(data, bytes);

    uint8_t type = 0, ver = 0; uint16_t flags = 0; uint64_t tick = 0;
    if (!r.u8(type) || !r.u8(ver) || !r.u16(flags) || !r.u64(tick)) return false;
    if (ver != 1) return false;

    if (type == RFH_BASELINE) {
        uint32_t count = 0; if (!r.u32(count)) return false;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t id = 0; if (!r.u32(id)) return false;
            RFH_T t{}; RFH_A a{};
#if RIFT_WIRE_Q16
            int16_t qx, qy, qz, qyaw; if (!r.i16(qx) || !r.i16(qy) || !r.i16(qz) || !r.i16(qyaw)) return false;
            t.px = qx / RIFT_Q16_POS_SCALE; t.py = qy / RIFT_Q16_POS_SCALE; t.pz = qz / RIFT_Q16_POS_SCALE; t.yaw = qyaw / RIFT_Q16_YAW_SCALE;
#else
            if (!r.f32(t.px) || !r.f32(t.py) || !r.f32(t.pz) || !r.f32(t.yaw)) return false;
#endif
            if (!r.u16(a.state)) return false; uint16_t pad = 0; if (!r.u16(pad)) return false;
            mirror.spawn(id, t, a);
        }
        tick_out = tick; return r.remaining() == 0; // baseline should end exactly here
    }
    else if (type == RFH_DELTA) {
        uint32_t n_spawn = 0, n_update = 0, n_destroy = 0; if (!r.u32(n_spawn) || !r.u32(n_update) || !r.u32(n_destroy)) return false;
        const uint32_t total_records = n_spawn + n_update;
        uint32_t seen_spawn = 0, seen_update = 0;
        for (uint32_t rec = 0; rec < total_records; ++rec) {
            // Disambiguate by client mirror: if alive(id) → UPDATE; else → SPAWN
            uint32_t id = 0; if (!r.u32(id)) return false;
            if (mirror.alive(id)) {
                uint8_t mask = 0, pad8 = 0; uint16_t pad16 = 0; if (!r.u8(mask) || !r.u8(pad8) || !r.u16(pad16)) return false;
                if (mask & 0x01) { RFH_T t{}; if (!r.f32(t.px) || !r.f32(t.py) || !r.f32(t.pz) || !r.f32(t.yaw)) return false; mirror.update_t(id, t); }
                if (mask & 0x02) { RFH_A a{}; if (!r.u16(a.state)) return false; uint16_t pad = 0; if (!r.u16(pad)) return false; mirror.update_a(id, a); }
                ++seen_update;
            }
            else {
                RFH_T t{}; RFH_A a{};
#if RIFT_WIRE_Q16
                int16_t qx, qy, qz, qyaw; if (!r.i16(qx) || !r.i16(qy) || !r.i16(qz) || !r.i16(qyaw)) return false;
                t.px = qx / RIFT_Q16_POS_SCALE; t.py = qy / RIFT_Q16_POS_SCALE; t.pz = qz / RIFT_Q16_POS_SCALE; t.yaw = qyaw / RIFT_Q16_YAW_SCALE;
#else
                if (!r.f32(t.px) || !r.f32(t.py) || !r.f32(t.pz) || !r.f32(t.yaw)) return false;
#endif
                if (!r.u16(a.state)) return false; uint16_t pad = 0; if (!r.u16(pad)) return false; mirror.spawn(id, t, a); ++seen_spawn;
            }
        }
        for (uint32_t i = 0; i < n_destroy; ++i) { uint32_t id = 0; if (!r.u32(id)) return false; mirror.destroy(id); }
        tick_out = tick; return (seen_spawn == n_spawn && seen_update == n_update);
    }

    return false; // unknown type
}

// Optional: encode a client input packet (EvInput layout used by Dummy path)
struct RFH_Input { uint32_t id; float mx, my; float ax, ay; uint32_t buttons; };
inline void RFH_encode_input(const RFH_Input& in, std::vector<uint8_t>& out) {
    out.resize(sizeof(RFH_Input)); std::memcpy(out.data(), &in, sizeof(RFH_Input));
}
