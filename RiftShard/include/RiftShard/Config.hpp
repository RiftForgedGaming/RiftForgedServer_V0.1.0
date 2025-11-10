#pragma once
#include <cstdint>

namespace rshard {
	struct Config {
		uint32_t dt_us = 5555;  // outer tick
		uint16_t snapshot_hz = 30;    // desired snapshot cadence
	};
	struct WorldConfig {
		float cellMeters = 512.f;   // tile size (m)
		float haloMeters = 24.f;    // overlap margin (m)
	};
}
