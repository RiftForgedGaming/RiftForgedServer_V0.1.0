#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <cstring>
#include <algorithm>

#include "include/RiftAPI/Types.hpp"
#include "include/RiftAPI/RiftAPI.hpp"
#include "include/RiftState/RiftState.hpp"

// minimal LE helpers
namespace rf_le {
    inline void u8(std::vector<uint8_t>& o, uint8_t v) { o.push_back(v); }
    inline void u16(std::vector<uint8_t>& o, uint16_t v) { o.push_back((uint8_t)(v)); o.push_back((uint8_t)(v >> 8)); }
    inline void u32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((uint8_t)(v >> (8 * i))); }
    inline void u64(std::vector<uint8_t>& o, uint64_t v) { for (int i = 0; i < 8; ++i) o.push_back((uint8_t)(v >> (8 * i))); }
    inline void f32(std::vector<uint8_t>& o, float f) { uint32_t u; std::memcpy(&u, &f, 4); u32(o, u); }

    inline bool rd_u8(const uint8_t*& p, const uint8_t* e, uint8_t& v) { if (e - p < 1) return false; v = *p++; return true; }
    inline bool rd_u16(const uint8_t*& p, const uint8_t* e, uint16_t& v) { if (e - p < 2) return false; v = (uint16_t)p[0] | ((uint16_t)p[1] << 8); p += 2; return true; }
    inline bool rd_u32(const uint8_t*& p, const uint8_t* e, uint32_t& v) { if (e - p < 4) return false; v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); p += 4; return true; }
    inline bool rd_u64(const uint8_t*& p, const uint8_t* e, uint64_t& v) {
        if (e - p < 8) return false; v = 0; for (int i = 0; i < 8; ++i) v |= (uint64_t)p[i] << (8 * i); p += 8; return true;
    }
    inline bool rd_f32(const uint8_t*& p, const uint8_t* e, float& f) { uint32_t u; if (!rd_u32(p, e, u)) return false; std::memcpy(&f, &u, 4); return true; }

    inline void str(std::vector<uint8_t>& o, const std::string& s) {
        u32(o, (uint32_t)s.size());
        o.insert(o.end(), s.begin(), s.end());
    }
    inline bool rd_str(const uint8_t*& p, const uint8_t* e, std::string& s) {
        uint32_t n; if (!rd_u32(p, e, n) || (size_t)(e - p) < n) return false;
        s.assign((const char*)p, (const char*)p + n); p += n; return true;
    }

    inline void vecEID(std::vector<uint8_t>& o, const std::vector<RF::EntityID>& v) {
        u32(o, (uint32_t)v.size());
        for (auto id : v) { u32(o, id.v); }
    }
    inline bool rd_vecEID(const uint8_t*& p, const uint8_t* e, std::vector<RF::EntityID>& v) {
        uint32_t n; if (!rd_u32(p, e, n)) return false;
        if ((size_t)(e - p) < n * 4ull) return false;
        v.resize(n);
        for (uint32_t i = 0; i < n; ++i) { uint32_t u; if (!rd_u32(p, e, u)) return false; RF::EntityID id{}; id.v = u; v[i] = id; }
        return true;
    }
}

namespace riftcmd {

    enum class Op : uint8_t {
        Spawn = 1,
        Despawn = 2,
        WaveStart = 3,
        WaveStop = 4,
        KillAll = 5,
        Teleport = 6
    };

    struct Spawn {
        RF::ArchetypeID   archetype{};  // existing
        RiftAPI::Vec3     pos{};        // (you used RiftAPI::Vec3; keep as is)
        float             yaw{ 0.f };
        uint16_t          team{ 0 };
        uint32_t          owner{ 0 };
        std::string       aiPreset;
        std::string       tag;
        float             radius{ 0.f };
        uint32_t          count{ 1 };
        float             lifespanSec{ 0.f };

        // NEW (optional, append-only):
        std::string       monsterId;    // if non-empty, spawn from MonsterDefs
        uint16_t          levelOverride{ 0 }; // 0 = auto/pick by archetype or md.lvlMin
    };

    struct Despawn {
        std::string tag;
        std::vector<RF::EntityID> ids;
    };
    struct WaveStart {
        std::string       tag;
        RF::ArchetypeID   archetype{};
        RiftAPI::Vec3     pos{};
        float             radius{ 0.f };
        uint16_t          team{ 0 };
        std::string       aiPreset;
        uint32_t          count{ 1 };
        float             intervalSec{ 3.f };
        uint32_t          bursts{ 1 };
    };
    struct Teleport {
        RF::EntityID      id{};
        RiftAPI::Vec3     pos{};
        float             yaw{ 0.f };
    };

    struct Command {
        Op         op{ Op::Spawn };
        Spawn      spawn{};
        Despawn    despawn{};
        WaveStart  waveStart{};
        Teleport   teleport{};
    };

    // ---------------- encode / decode ----------------
    inline bool encode(const Command& c, std::vector<uint8_t>& out) {
        using namespace rf_le;
        out.clear();
        u8(out, (uint8_t)c.op);

        switch (c.op) {
        case Op::Spawn: {
            // [op][arch.u32][pos f32*3][yaw f32][team u16][owner u32][ai str][tag str][radius f32][count u32][life f32]
            u32(out, (uint32_t)c.spawn.archetype); // NO .v
            f32(out, c.spawn.pos.x); f32(out, c.spawn.pos.y); f32(out, c.spawn.pos.z);
            f32(out, c.spawn.yaw);
            u16(out, c.spawn.team);
            u32(out, c.spawn.owner);
            str(out, c.spawn.aiPreset);
            str(out, c.spawn.tag);
            f32(out, c.spawn.radius);
            u32(out, c.spawn.count);
            f32(out, c.spawn.lifespanSec);
            // append-only extras (write presence + payload):
            rf_le::u8(out, c.spawn.monsterId.empty() ? 0u : 1u);
            if (!c.spawn.monsterId.empty()) { rf_le::str(out, c.spawn.monsterId); }
            rf_le::u16(out, c.spawn.levelOverride);
            break;
        }
        case Op::Despawn: {
            str(out, c.despawn.tag);
            vecEID(out, c.despawn.ids);
            break;
        }
        case Op::WaveStart: {
            str(out, c.waveStart.tag);
            u32(out, (uint32_t)c.waveStart.archetype); // NO .v
            f32(out, c.waveStart.pos.x); f32(out, c.waveStart.pos.y); f32(out, c.waveStart.pos.z);
            f32(out, c.waveStart.radius);
            u16(out, c.waveStart.team);
            str(out, c.waveStart.aiPreset);
            u32(out, c.waveStart.count);
            f32(out, c.waveStart.intervalSec);
            u32(out, c.waveStart.bursts);
            break;
        }
        case Op::WaveStop: {
            str(out, c.waveStart.tag);
            break;
        }
        case Op::KillAll: {
            break;
        }
        case Op::Teleport: {
            u32(out, c.teleport.id.v);
            f32(out, c.teleport.pos.x); f32(out, c.teleport.pos.y); f32(out, c.teleport.pos.z);
            f32(out, c.teleport.yaw);
            break;
        }
        default: return false;
        }
        return true;
    }

    inline bool decode(const uint8_t* buf, size_t len, Command& out) {
        using namespace rf_le;
        if (!buf || !len) return false;
        const uint8_t* p = buf; const uint8_t* e = buf + len;
        uint8_t opb{};
        if (!rd_u8(p, e, opb)) return false;
        out = Command{}; out.op = (Op)opb;

        switch (out.op) {
        case Op::Spawn: {
            uint32_t arch; if (!rd_u32(p, e, arch)) return false; out.spawn.archetype = (RF::ArchetypeID)arch;
            if (!rd_f32(p, e, out.spawn.pos.x)) return false;
            if (!rd_f32(p, e, out.spawn.pos.y)) return false;
            if (!rd_f32(p, e, out.spawn.pos.z)) return false;
            if (!rd_f32(p, e, out.spawn.yaw)) return false;
            if (!rd_u16(p, e, out.spawn.team)) return false;
            if (!rd_u32(p, e, out.spawn.owner)) return false;
            if (!rd_str(p, e, out.spawn.aiPreset)) return false;
            if (!rd_str(p, e, out.spawn.tag)) return false;
            if (!rd_f32(p, e, out.spawn.radius)) return false;
            if (!rd_u32(p, e, out.spawn.count)) return false;
            if (!rd_f32(p, e, out.spawn.lifespanSec)) return false;

            // appended optional fields; guard with remaining length
            uint8_t hasId = 0;
            if (p < e && rf_le::rd_u8(p, e, hasId)) {
                if (hasId) {
                    if (!rf_le::rd_str(p, e, out.spawn.monsterId)) return false;
                }
                uint16_t lvl = 0;
                if (!rf_le::rd_u16(p, e, lvl)) return false;
                out.spawn.levelOverride = lvl;
            }
            break;
        }
        case Op::Despawn: {
            if (!rd_str(p, e, out.despawn.tag)) return false;
            if (!rd_vecEID(p, e, out.despawn.ids)) return false;
            break;
        }
        case Op::WaveStart: {
            if (!rd_str(p, e, out.waveStart.tag)) return false;
            uint32_t arch; if (!rd_u32(p, e, arch)) return false; out.waveStart.archetype = (RF::ArchetypeID)arch;
            if (!rd_f32(p, e, out.waveStart.pos.x)) return false;
            if (!rd_f32(p, e, out.waveStart.pos.y)) return false;
            if (!rd_f32(p, e, out.waveStart.pos.z)) return false;
            if (!rd_f32(p, e, out.waveStart.radius)) return false;
            if (!rd_u16(p, e, out.waveStart.team)) return false;
            if (!rd_str(p, e, out.waveStart.aiPreset)) return false;
            if (!rd_u32(p, e, out.waveStart.count)) return false;
            if (!rd_f32(p, e, out.waveStart.intervalSec)) return false;
            if (!rd_u32(p, e, out.waveStart.bursts)) return false;
            break;
        }
        case Op::WaveStop: {
            if (!rd_str(p, e, out.waveStart.tag)) return false;
            break;
        }
        case Op::KillAll: {
            break;
        }
        case Op::Teleport: {
            uint32_t idu; if (!rd_u32(p, e, idu)) return false; out.teleport.id.v = idu;
            if (!rd_f32(p, e, out.teleport.pos.x)) return false;
            if (!rd_f32(p, e, out.teleport.pos.y)) return false;
            if (!rd_f32(p, e, out.teleport.pos.z)) return false;
            if (!rd_f32(p, e, out.teleport.yaw)) return false;
            break;
        }
        default: return false;
        }

        return p == e; // must consume exactly
    }

    // ---------------- apply to API ----------------
    inline void apply(const Command& c, RiftAPI::API& api) {
        using RiftAPI::SpawnParams;
        using RiftAPI::Vec3;

        switch (c.op) {
        case Op::Spawn: {
            const uint32_t n = (std::max)(1u, c.spawn.count);
            const float R = (std::max)(0.f, c.spawn.radius);
            for (uint32_t i = 0; i < n; ++i) {
                float t = (R > 0.f && n > 1) ? (float)i / (float)(n - 1) : 0.f;
                float ang = 6.2831853f * t;
                float r = (R > 0.f) ? R * ((n == 1) ? 0.f : (0.25f + 0.75f * t)) : 0.f;

                Vec3 p{ c.spawn.pos.x + r * std::cosf(ang),
                        c.spawn.pos.y, // Usually Y is up, radius spread should be on XZ plane
                        c.spawn.pos.z + r * std::sinf(ang) };

                // FIX: Initialize Transform via members to match RiftState expectations
                RF::Transform xf;
                xf.px = (double)p.x;
                xf.py = (double)p.y;
                xf.pz = (double)p.z;
                xf.yaw = (double)c.spawn.yaw;

                SpawnParams sp{};
                sp.archetype = c.spawn.archetype;
                sp.xform = xf;
                sp.tag = c.spawn.tag.empty() ? nullptr : c.spawn.tag.c_str();

                (void)api.spawn(sp);
            }
            break;
        }
        case Op::Despawn: {
            for (auto id : c.despawn.ids) { (void)api.despawn(id); }
            if (!c.despawn.tag.empty()) {
                std::vector<RF::EntityID> ids;
                api.tagCollect(c.despawn.tag.c_str(), ids);
                for (auto id : ids) { (void)api.despawn(id); }
            }
            break;
        }
        case Op::KillAll: {
            std::vector<RiftAPI::Nearby> near;
            api.querySphere(Vec3{ 0,0,0 }, 1e6f, /*mask*/0, near);
            for (auto& n : near) (void)api.despawn(n.id);
            break;
        }
        case Op::Teleport: {
            api.teleport(c.teleport.id, c.teleport.pos, c.teleport.yaw);
            break;
        }
        case Op::WaveStart: {
            Command tmp; tmp.op = Op::Spawn;
            tmp.spawn.archetype = c.waveStart.archetype;
            tmp.spawn.pos = c.waveStart.pos;
            tmp.spawn.yaw = 0.f;
            tmp.spawn.radius = c.waveStart.radius;
            tmp.spawn.count = c.waveStart.count;
            tmp.spawn.tag = c.waveStart.tag;
            apply(tmp, api);
            break;
        }
        case Op::WaveStop: {
            if (!c.waveStart.tag.empty()) {
                Command tmp; tmp.op = Op::Despawn; tmp.despawn.tag = c.waveStart.tag;
                apply(tmp, api);
            }
            break;
        }
        default: break;
        }
    }

} // namespace riftcmd