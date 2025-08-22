#include <vector>
#include <unordered_map>

// Server: TerrainService.hpp
struct TerrainTileKey { int32_t x, y; }; // tile index in world space
struct TerrainTile {
	std::vector<float> heights; // W*H
	int W, H; float metersPerSample;
	float minZ, maxZ;
};

class TerrainService {
public:
	void Init(float metersPerSample, int tileRes); // e.g., 1.0m, 256^2
	const TerrainTile& GetOrBuild(TerrainTileKey k);

private:
	TerrainTile BuildTile(TerrainTileKey k); // deterministic noise/loader
	std::unordered_map<int64_t, TerrainTile> cache_;
	int W_ = 256, H_ = 256; float mps_ = 1.0f;
};

// key -> 64-bit
inline int64_t Key(int32_t x, int32_t y) { return (int64_t(x) << 32) ^ uint32_t(y); }
