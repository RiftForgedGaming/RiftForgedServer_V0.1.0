// RiftTime_Test.cpp — VS2022 Console test for RiftTime (RFT)
// Build: New Console App → add this file → add Project Reference to RiftTime (static lib)
// Run: should print write + verify messages and exit 0.

#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <string>

#include "RiftTime.hpp"

using namespace RFT;

struct InputRec {
    uint32_t seq;
    float ax, ay;
    uint32_t buttons;
};

int main() {
    const uint32_t dt_us = 8333;       // ~120 Hz
    const uint64_t start_tick = 1000;  // arbitrary
    const int      ticks = 300;        // small sample
    const char* path = "rft_test.rec";

    // --- Write a deterministic replay ---
    RtRecorder rec;
    if (!rec.begin(path, dt_us, start_tick)) {
        std::cerr << "Recorder begin failed\n"; return 1;
    }
    RtClock clock; clock.init(dt_us, start_tick);

    for (int i = 0; i < ticks; ++i) {
        InputRec in{ (uint32_t)i, float(i) * 0.1f, -float(i) * 0.05f, (uint32_t)(i & 0xFF) };
        // record input
        if (!rec.append_input(clock.tick(), &in, (uint32_t)sizeof(in))) {
            std::cerr << "append_input failed at tick " << clock.tick() << "\n"; return 2;
        }
        // compute per-tick hash (example: hash tick + input bytes)
        RtHasher h; h.reset();
        h.add_u64(clock.tick());
        h.add_bytes(&in, sizeof(in));
        if (!rec.append_hash(clock.tick(), h.finish())) {
            std::cerr << "append_hash failed at tick " << clock.tick() << "\n"; return 3;
        }
        clock.step();
    }
    rec.end();
    std::cout << "Wrote replay: " << ticks << " ticks → " << path << "\n";

    // --- Read back and verify determinism ---
    RtReplayReader rr;
    if (!rr.open(path)) { std::cerr << "Replay open failed\n"; return 4; }
    if (rr.dt_us() != dt_us || rr.start_tick() != start_tick) {
        std::cerr << "Header mismatch\n"; return 5;
    }

    uint64_t expected_tick = start_tick;
    int inputs_seen = 0, hashes_seen = 0;
    InputRec last{};
    RtHasher cur; cur.reset();

    RecEvent ev;
    while (rr.next(ev)) {
        if (ev.type == RecType::INPUT) {
            assert(ev.tick == expected_tick);
            assert(ev.payload.size() == sizeof(InputRec));
            std::memcpy(&last, ev.payload.data(), sizeof(InputRec));
            cur.reset();
            cur.add_u64(ev.tick);
            cur.add_bytes(&last, sizeof(InputRec));
            ++inputs_seen;
        }
        else if (ev.type == RecType::HASH) {
            assert(ev.tick == expected_tick);
            assert(ev.payload.size() == 8);
            uint64_t rec_hash = 0; std::memcpy(&rec_hash, ev.payload.data(), 8);
            assert(rec_hash == cur.finish());
            ++hashes_seen; ++expected_tick;
        }
        else {
            std::cerr << "Unknown record type\n"; return 6;
        }
    }

    assert(inputs_seen == ticks && hashes_seen == ticks);
    std::cout << "RiftTime replay verify: OK (" << inputs_seen << " ticks)\n";
    return 0;
}
