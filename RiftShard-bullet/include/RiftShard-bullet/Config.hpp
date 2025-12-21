#pragma once
#include <cstdint>

namespace rshard {

    struct Config {
        // Outer simulation tick (SyncServer tick), in microseconds
        std::uint32_t dt_us = 5555;

        // Snapshot output rate target (SyncServer -> clients)
        std::uint16_t snapshot_hz = 30;

        // Physics stepping policy
        float physics_fixed_dt = 1.0f / 120.0f;  // Bullet fixed step
        int   physics_max_substeps = 1;          // clamp spiral of death

        // Query budget (per tick, per world) — prevents “query spam” from killing perf
        std::uint32_t max_raycast_queries_per_tick = 2000;
        std::uint32_t max_sweep_queries_per_tick = 500;

        // Interest-driven tile activation
        float interest_radius_m = 1024.0f;       // how far around players/bosses we keep tiles active
        std::uint32_t max_interest_sources = 128; // cap input list to avoid pathological cases
    };

} // namespace rshard
