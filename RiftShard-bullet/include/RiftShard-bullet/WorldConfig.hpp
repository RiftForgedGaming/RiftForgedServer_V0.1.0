#pragma once
#include <cstdint>

namespace rshard {

    struct WorldConfig {
        float cellMeters = 512.f;   // tile size (m)
        float haloMeters = 24.f;    // overlap margin (m)

        // AOI grid sizing (for your queryAOI helper)
        float aoiCellMeters = 192.f;

        // Tile cap safety (avoid unbounded memory if interest explodes)
        std::uint32_t max_active_tiles = 256;
    };

} // namespace rshard
