// RiftSelfCheck.hpp — Drop‑in server‑side mirror/hash parity using RFH_Wire_Decode
// Purpose: Without a network client, validate your wire frames by decoding them
//          immediately on the server and checking per‑tick hash parity.
// How to use:
//   1) Ensure you have:  #include <RFH_Wire_Decode/rfh_wire_decode.hpp>
//   2) Add a member to your server class:  RiftSelfCheck selfcheck_;
//   3) After you build a snapshot and compute the authoritative state hash (sh), call:
//        selfcheck_.on_frame(snap_.frame(), sh);
//   4) (Optional) Every 60 ticks print window OK/mismatch counts via selfcheck_.heartbeat(window_start, now).
//
// This keeps your bring‑up tight: if decode format or ordering ever drifts,
// you’ll see an immediate mismatch at the exact tick.

#pragma once
#include <cstdint>
#include <vector>
#include <iostream>
#include <cassert>
#include "../RFH_Wire_Decode/rfh_wire_decode.hpp"

class RiftSelfCheck {
public:
    void reset() {
        mirror_.clear(); ok_ = 0; bad_ = 0; last_tick_ = 0;
    }

    void on_frame(const std::vector<uint8_t>& frame, uint64_t server_state_hash) {
        uint64_t tick = 0; bool ok = RFH_apply_frame(mirror_, frame.data(), frame.size(), tick);
        if (!ok) { ++bad_; last_tick_ = tick; std::cerr << "[SELFCHK] decode error at tick=" << tick << " bytes=" << frame.size() << "\n"; return; }
        const uint64_t client_hash = mirror_.state_hash();
        if (client_hash != server_state_hash) {
            ++bad_; last_tick_ = tick;
            std::cerr << "[SELFCHK] HASH MISMATCH at tick=" << tick
                << " client_hash=0x" << std::hex << client_hash
                << " server_hash=0x" << server_state_hash << std::dec << "\n";
        }
        else {
            ++ok_; last_tick_ = tick;
        }
    }

    void heartbeat(uint64_t window_start_tick, uint64_t now_tick) {
        const uint64_t total = ok_ + bad_;
        if (total == 0) return;
        std::cout << "selfchk_window=[" << window_start_tick << ".." << now_tick << "]"
            << " ok=" << ok_ << " bad=" << bad_ << "\n";
        ok_ = bad_ = 0; // reset window counters
    }

private:
    RFHClientMirror mirror_{};
    uint64_t ok_ = 0, bad_ = 0, last_tick_ = 0;
};
