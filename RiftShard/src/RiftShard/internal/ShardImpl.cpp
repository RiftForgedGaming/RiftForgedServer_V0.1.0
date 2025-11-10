#include "pch.h"
#include "ShardImpl.hpp"

// Pull in the heavy stuff ONLY here:
#include <vector>
#include <string>
#include <iostream>
#include <cstdint>

// === your existing includes from the TU ===
#include "include/rifttime/RiftTime.hpp"
#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"
#include "include/RiftAbilities/RiftAbilities.hpp"
#include "include/RiftAI/RiftAI.hpp"

// Wire core (defines ::RiftHandler::Wire::{Header,Kind,kVersion,PackHeader})
#include "src/core/serialization/rfh_wire_core.hpp"

// (ok to keep; not strictly needed for Ping, but harmless)
#include "src/core/s2c_messages/s2c_messages.hpp"

// ---------------------
//  Wire helpers (LE)
// ---------------------
static inline uint16_t rf_le16(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}
static inline uint32_t rf_le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
static inline void rf_pack_le64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(uint8_t((v >> (i * 8)) & 0xFF));
}
struct RF_ParsedHdr {
    bool ok = false; uint16_t kind = 0, ver = 0; uint32_t len = 0; const uint8_t* body = nullptr;
};
static RF_ParsedHdr rf_parse_hdr_3field(const uint8_t* data, size_t n) {
    RF_ParsedHdr H; if (n < 8) return H;
    const uint16_t k = rf_le16(data + 0);
    const uint16_t v = rf_le16(data + 2);
    const uint32_t L = rf_le32(data + 4);
    if (8ull + (uint64_t)L > n) return H;
    H.ok = true; H.kind = k; H.ver = v; H.len = L; H.body = data + 8; return H;
}

namespace rshard {

    // shard-local tick counter so we can compute server_ms for Pong
    static uint64_t g_tick = 0;

    bool RiftShard::Impl::init(const Config& cfg, SendFn send, ActiveConnsFn listActive, const DbBridge& db) {
        dt_us_ = cfg.dt_us;
        snap_hz_ = cfg.snapshot_hz;
        send_ = std::move(send);
        listActive_ = std::move(listActive);
        db_ = &db;

        g_tick = 0;
        // PHASE 1: keep behavior in RiftSyncServer until we move systems.
        return true;
    }

    void RiftShard::Impl::on_connect(ConnId /*c*/) { /* phase 1: no-op */ }
    void RiftShard::Impl::on_disconnect(ConnId /*c*/) { /* phase 1: no-op */ }

    void RiftShard::Impl::on_packet(ConnId c, const uint8_t* data, uint32_t n) {
        const auto H = rf_parse_hdr_3field(data, n);
        // Require exact wire version
        if (!H.ok || H.ver != ::RiftHandler::Wire::kVersion) return;

        // --- shard owns Ping only (for now) ---
        if (H.kind == static_cast<uint16_t>(::RiftHandler::Wire::Kind::C2S_Ping)) {
            // Body = 16 bytes: [0..7] client_ts_ms (u64), [8..15] ignored
            uint64_t client_ts_ms = 0;
            if (H.len >= 8 && H.body) {
                const uint8_t* p = H.body;
                for (int i = 0; i < 8; ++i) client_ts_ms |= (uint64_t)p[i] << (8 * i);
            }
            const uint64_t server_ms = (g_tick * (uint64_t)dt_us_) / 1000ull;

            std::vector<uint8_t> frame;
            frame.reserve(8 + 16);
            ::RiftHandler::Wire::Header hh{
                static_cast<uint16_t>(::RiftHandler::Wire::Kind::S2C_Pong),
                ::RiftHandler::Wire::kVersion,
                16u
            };
            ::RiftHandler::Wire::PackHeader(frame, hh);
            rf_pack_le64(frame, client_ts_ms);
            rf_pack_le64(frame, server_ms);

            if (send_) send_(c, frame.data(), (uint32_t)frame.size());
            return;
        }

        // other kinds still handled by RiftSyncServer for now
    }

    void RiftShard::Impl::tick() {
        // later the full sim moves here; for now just keep time for Ping
        ++g_tick;
    }

    void RiftShard::Impl::set_conn_identity(ConnId c, uint64_t u, uint64_t ch) {
        conn2user_[c] = u;
        conn2char_[c] = ch;
    }

    void RiftShard::Impl::shutdown() {
        // later: teardown terrain/physics
    }

} // namespace rshard
