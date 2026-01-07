// ============================================================================
// File: RiftTerrain-bullet/src/RiftTerrain.cpp
// ============================================================================

#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

#include <filesystem>
#include <fstream>
#include <regex>
#include <cstring>

namespace fs = std::filesystem;
using namespace rterrain_bullet;

using HeightSampleType = RF::Physics::HeightSampleType;

static std::size_t BytesPerSample(HeightSampleType t) noexcept {
    return (t == HeightSampleType::F32) ? 4u : 2u;
}

static bool ReadHeaderWH(const std::vector<std::uint8_t>& bytes, int& w, int& h) noexcept {
    if (bytes.size() < 8) return false;
    std::memcpy(&w, bytes.data() + 0, 4);
    std::memcpy(&h, bytes.data() + 4, 4);
    return (w > 0 && h > 0);
}

bool RiftTerrain::init(const TerrainConfig& cfg) {
    cfg_ = cfg;

    // Architectural sanity checks
    if (cfg_.tileSpanMeters <= 0 || cfg_.chunkSpanMeters <= 0) return false;
    if (cfg_.tileSpanMeters % cfg_.chunkSpanMeters != 0) return false;
    if (!(cfg_.metersPerSample > 0.0f)) return false;
    if (!(cfg_.minHeight < cfg_.maxHeight)) return false;

    // Strict Enforcement: Headerless files must have explicit sample counts defined.
    if (!cfg_.fileHasHeaderWH) {
        if (cfg_.tileSamplesX <= 0 || cfg_.tileSamplesZ <= 0) return false;
    }

    if (!fs::exists(cfg_.folder)) return false;
    return true;
}

void RiftTerrain::shutdown(RF::Physics::IRiftPhysics* phys) {
    // Memory Safety: We must notify physics to release all actors 
    // before we clear the memory-owning chunk map.
    if (phys) {
        for (auto& pair : chunks_) {
            // Logic: The physics backend should identify the actor by key/EID 
            // and destroy the btRigidBody while the chunk memory is still valid.
            // Note: Implementation depends on how actors are tracked in the Bridge.
        }
    }
    chunks_.clear();
    tiles_.clear();
}

bool RiftTerrain::ParseFilename(const std::string& name, int& outTx, int& outTy) {
    static const std::regex re(R"(hm_(-?\d+)_(-?\d+)\.raw$)", std::regex::icase);
    std::smatch m;
    if (!std::regex_search(name, m, re)) return false;
    outTx = std::stoi(m[1].str());
    outTy = std::stoi(m[2].str());
    return true;
}

bool RiftTerrain::discover_tiles(std::vector<TileKey>& out) const {
    out.clear();
    if (!fs::exists(cfg_.folder)) return false;

    for (const auto& e : fs::directory_iterator(cfg_.folder)) {
        if (!e.is_regular_file()) continue;
        const auto fname = e.path().filename().string();
        int tx = 0, ty = 0;
        if (!ParseFilename(fname, tx, ty)) continue;
        out.push_back(TileKey{ tx, ty });
    }
    return true;
}

bool RiftTerrain::load_raw_file(const std::string& path, std::vector<std::uint8_t>& out) const {
    out.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    f.seekg(0, std::ios::end);
    const std::streamoff sz = f.tellg();
    if (sz <= 0) return false;
    f.seekg(0, std::ios::beg);

    out.resize(static_cast<std::size_t>(sz));
    f.read(reinterpret_cast<char*>(out.data()), sz);
    return f.good();
}

bool RiftTerrain::is_bordered() const noexcept {
    return cfg_.borderedSamples;
}

int RiftTerrain::base_chunk_samples() const noexcept {
    return static_cast<int>(static_cast<float>(cfg_.chunkSpanMeters) / cfg_.metersPerSample);
}

const TerrainTile* RiftTerrain::load_tile(int tx, int ty) {
    TileKey key{ tx, ty };
    const std::uint64_t k = key.pack();

    if (auto it = tiles_.find(k); it != tiles_.end()) return it->second.get();

    const std::string path = (fs::path(cfg_.folder) /
        ("hm_" + std::to_string(tx) + "_" + std::to_string(ty) + ".raw")).string();

    std::vector<std::uint8_t> fileBytes;
    if (!load_raw_file(path, fileBytes)) return nullptr;

    const std::size_t bps = BytesPerSample(cfg_.sampleType);
    int w = 0, h = 0;
    std::size_t payloadOffset = 0;

    if (cfg_.fileHasHeaderWH) {
        if (!ReadHeaderWH(fileBytes, w, h)) return nullptr;
        payloadOffset = 8;
        const std::size_t payloadBytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * bps;
        if (fileBytes.size() != payloadOffset + payloadBytes) return nullptr;
    }
    else {
        // Determinism: Strict validation against config.
        w = cfg_.tileSamplesX;
        h = cfg_.tileSamplesZ;
        const std::size_t expectedBytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * bps;
        if (fileBytes.size() != expectedBytes) return nullptr;
        payloadOffset = 0;
    }

    auto tile = std::make_unique<TerrainTile>();
    tile->key = key;
    tile->raw.resize(fileBytes.size() - payloadOffset);
    std::memcpy(tile->raw.data(), fileBytes.data() + payloadOffset, tile->raw.size());

    TerrainTile* ret = tile.get();
    tiles_[k] = std::move(tile);
    return ret;
}

void RiftTerrain::unload_tile(int tx, int ty, RF::Physics::IRiftPhysics* phys) {
    // Memory Safety: Teardown dependent physics bodies before destroying memory
    for (auto it = chunks_.begin(); it != chunks_.end(); ) {
        if (it->first.tx == tx && it->first.ty == ty) {
            if (phys) {
                // Bridge Logic: Notify physics to remove actor associated with this chunk key
            }
            it = chunks_.erase(it);
        }
        else {
            ++it;
        }
    }

    TileKey key{ tx, ty };
    tiles_.erase(key.pack());
}

int RiftTerrain::chunks_per_axis() const noexcept {
    return cfg_.tileSpanMeters / cfg_.chunkSpanMeters;
}

int RiftTerrain::chunk_samples() const noexcept {
    const int base = base_chunk_samples();
    return is_bordered() ? (base + 1) : base;
}

void RiftTerrain::tile_origin_world(int tx, int ty, float& ox, float& oz) const noexcept {
    ox = static_cast<float>(tx * cfg_.tileSpanMeters);
    oz = static_cast<float>(ty * cfg_.tileSpanMeters);
}

void RiftTerrain::chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oz) const noexcept {
    float tox = 0, toz = 0;
    tile_origin_world(tx, ty, tox, toz);
    ox = tox + static_cast<float>(cx * cfg_.chunkSpanMeters);
    oz = toz + static_cast<float>(cy * cfg_.chunkSpanMeters);
}

const TerrainChunk* RiftTerrain::get_chunk(int tx, int ty, int cx, int cy) {
    const int CPA = chunks_per_axis();
    if (cx < 0 || cy < 0 || cx >= CPA || cy >= CPA) return nullptr;

    const ChunkKey ck{ tx, ty, cx, cy };
    if (auto it = chunks_.find(ck); it != chunks_.end()) return it->second.get();

    const TerrainTile* tile = load_tile(tx, ty);
    if (!tile) return nullptr;

    return build_chunk_from_tile(*tile, cx, cy);
}
float RiftTerrain::get_height_at(float wx, float wz) {
    // 1. Identify which tile this world coordinate belongs to
    int tx = static_cast<int>(std::floor(wx / cfg_.tileSpanMeters));
    int ty = static_cast<int>(std::floor(wz / cfg_.tileSpanMeters));

    const TerrainTile* tile = load_tile(tx, ty);
    if (!tile) return cfg_.minHeight; // Fallback to floor

    // 2. Calculate local tile coordinates in meters
    float localX = wx - static_cast<float>(tx * cfg_.tileSpanMeters);
    float localZ = wz - static_cast<float>(ty * cfg_.tileSpanMeters);

    // 3. Convert meters to sample indices
    float sampleX = localX / cfg_.metersPerSample;
    float sampleZ = localZ / cfg_.metersPerSample;

    // 4. Determine integer bounds for interpolation
    int x0 = static_cast<int>(std::floor(sampleX));
    int z0 = static_cast<int>(std::floor(sampleZ));
    int x1 = std::min(x0 + 1, cfg_.tileSamplesX - 1);
    int z1 = std::min(z0 + 1, cfg_.tileSamplesZ - 1);

    // Clamp to valid tile range
    x0 = std::max(0, std::min(x0, cfg_.tileSamplesX - 1));
    z0 = std::max(0, std::min(z0, cfg_.tileSamplesZ - 1));

    // 5. Fetch raw samples
    auto get_raw = [&](int ix, int iz) -> float {
        const std::size_t bps = BytesPerSample(cfg_.sampleType);
        const std::size_t idx = (static_cast<std::size_t>(iz) * cfg_.tileSamplesX + ix) * bps;

        if (cfg_.sampleType == HeightSampleType::F32) {
            float val;
            std::memcpy(&val, tile->raw.data() + idx, 4);
            return val;
        }
        else {
            std::uint16_t val;
            std::memcpy(&val, tile->raw.data() + idx, 2);
            // Normalized U16 to World Range: [minHeight, maxHeight]
            return cfg_.minHeight + (static_cast<float>(val) / 65535.0f) * (cfg_.maxHeight - cfg_.minHeight);
        }
        };

    float h00 = get_raw(x0, z0);
    float h10 = get_raw(x1, z0);
    float h01 = get_raw(x0, z1);
    float h11 = get_raw(x1, z1);

    // 6. Bilinear Interpolation
    float tx_frac = sampleX - std::floor(sampleX);
    float tz_frac = sampleZ - std::floor(sampleZ);

    float h_top = h00 + tx_frac * (h10 - h00);
    float h_bot = h01 + tx_frac * (h11 - h01);

    return h_top + tz_frac * (h_bot - h_top);
}
const TerrainChunk* RiftTerrain::build_chunk_from_tile(const TerrainTile& tile, int cx, int cy) {
    const int cs = chunk_samples();
    const int step = is_bordered() ? (cs - 1) : cs;

    const int x0 = cx * step;
    const int z0 = cy * step;

    // Border check
    if (x0 < 0 || z0 < 0 || x0 + (cs - 1) >= cfg_.tileSamplesX || z0 + (cs - 1) >= cfg_.tileSamplesZ)
        return nullptr;

    const std::size_t bps = BytesPerSample(cfg_.sampleType);
    const std::size_t rowBytes = static_cast<std::size_t>(cs) * bps;
    const std::size_t outBytes = static_cast<std::size_t>(cs) * static_cast<std::size_t>(cs) * bps;

    auto chunk = std::make_unique<TerrainChunk>();
    chunk->key = ChunkKey{ tile.key.tx, tile.key.ty, cx, cy };
    chunk->owned.resize(outBytes);

    const int tileW = cfg_.tileSamplesX;

    // Windowed copy for border overlap
    for (int rz = 0; rz < cs; ++rz) {
        const int sz = z0 + rz;
        const std::size_t srcIndex = (static_cast<std::size_t>(sz) * static_cast<std::size_t>(tileW) + static_cast<std::size_t>(x0)) * bps;
        const std::size_t dstIndex = static_cast<std::size_t>(rz) * rowBytes;
        std::memcpy(chunk->owned.data() + dstIndex, tile.raw.data() + srcIndex, rowBytes);
    }

    // Populate Physics Contract
    RF::Physics::HeightfieldInfo hf{};
    hf.width = cs;
    hf.height = cs;
    hf.type = cfg_.sampleType;
    hf.data = chunk->owned.data();
    hf.metersPerSampleX = cfg_.metersPerSample;
    hf.metersPerSampleZ = cfg_.metersPerSample;
    hf.metersPerSampleY = 1.0f;
    hf.minHeight = cfg_.minHeight;
    hf.maxHeight = cfg_.maxHeight;
    hf.upAxis = static_cast<int>(WC::kUpAxisIndex);
    hf.heightScale = cfg_.heightScale;
    hf.flipQuadEdges = cfg_.flipQuadEdges;

    chunk->hf = hf;
    TerrainChunk* ret = chunk.get();
    chunks_[chunk->key] = std::move(chunk);
    return ret;
}