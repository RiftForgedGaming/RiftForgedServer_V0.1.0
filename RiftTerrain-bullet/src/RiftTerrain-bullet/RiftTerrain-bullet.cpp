// ============================================================================
// File: RiftTerrain-bullet/src/RiftTerrain.cpp
// Canonical: Left-Handed (LH) + Y-up
//   - Tiles span world X/Z
//   - Height along +Y
// ============================================================================

#include "../../include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

#include <filesystem>
#include <fstream>
#include <regex>
#include <cstring>

namespace fs = std::filesystem;
using namespace rterrain_bullet;

static std::uint64_t TileKeyU64(int tx, int ty) noexcept {
    return (std::uint64_t(std::uint32_t(tx)) << 32) ^ std::uint32_t(ty);
}

static bool ReadHeaderWH(const std::vector<std::uint8_t>& bytes, int& w, int& h) noexcept {
    if (bytes.size() < 8) return false;
    std::memcpy(&w, bytes.data() + 0, 4);
    std::memcpy(&h, bytes.data() + 4, 4);
    return (w > 0 && h > 0);
}

static std::size_t BytesPerSample(RiftPhys::HeightSampleType t) noexcept {
    return (t == RiftPhys::HeightSampleType::F32) ? 4u : 2u;
}

bool RiftTerrain::init(const TerrainConfig& cfg) {
    cfg_ = cfg;

    if (cfg_.tileSpanMeters <= 0 || cfg_.chunkSpanMeters <= 0) return false;
    if (cfg_.tileSpanMeters % cfg_.chunkSpanMeters != 0) return false;
    if (!(cfg_.metersPerSample > 0.0f)) return false;

    if (!(cfg_.minHeight < cfg_.maxHeight)) return false;

    if (cfg_.tileSamplesX < 0) cfg_.tileSamplesX = 0;
    if (cfg_.tileSamplesZ < 0) cfg_.tileSamplesZ = 0;

    if (!fs::exists(cfg_.folder)) return false;
    return true;
}

void RiftTerrain::shutdown() {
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

    out.resize(std::size_t(sz));
    f.read(reinterpret_cast<char*>(out.data()), sz);
    return f.good();
}

bool RiftTerrain::is_bordered() const noexcept {
    if (cfg_.borderedSamples) return true;
    return (cfg_.tileSamplesX == 4097 && cfg_.tileSamplesZ == 4097);
}

int RiftTerrain::base_chunk_samples() const noexcept {
    return int(float(cfg_.chunkSpanMeters) / cfg_.metersPerSample);
}

const TerrainTile* RiftTerrain::load_tile(int tx, int ty) {
    const std::uint64_t k = TileKeyU64(tx, ty);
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

        const std::size_t payloadBytes = std::size_t(w) * std::size_t(h) * bps;
        if (fileBytes.size() != payloadOffset + payloadBytes) return nullptr;
    }
    else {
        const std::size_t payloadBytes = fileBytes.size();
        if (payloadBytes % bps != 0) return nullptr;

        if (cfg_.tileSamplesX > 0 && cfg_.tileSamplesZ > 0) {
            w = cfg_.tileSamplesX;
            h = cfg_.tileSamplesZ;
            if (payloadBytes != std::size_t(w) * std::size_t(h) * bps) return nullptr;
        }
        else {
            const std::size_t samples = payloadBytes / bps;
            const std::size_t s4096 = 4096ull * 4096ull;
            const std::size_t s4097 = 4097ull * 4097ull;

            if (samples == s4097) { w = 4097; h = 4097; }
            else if (samples == s4096) { w = 4096; h = 4096; }
            else return nullptr;
        }
        payloadOffset = 0;
    }

    if (cfg_.tileSamplesX <= 0) cfg_.tileSamplesX = w;
    if (cfg_.tileSamplesZ <= 0) cfg_.tileSamplesZ = h;

    if (w != cfg_.tileSamplesX || h != cfg_.tileSamplesZ) return nullptr;

    if (cfg_.borderedSamples) {
        const int expected = int(float(cfg_.tileSpanMeters) / cfg_.metersPerSample) + 1;
        if (w != expected || h != expected) return nullptr;
    }

    auto tile = std::make_unique<TerrainTile>();
    tile->key = TileKey{ tx, ty };

    tile->raw.resize(fileBytes.size() - payloadOffset);
    std::memcpy(tile->raw.data(), fileBytes.data() + payloadOffset, tile->raw.size());

    TerrainTile* ret = tile.get();
    tiles_[k] = std::move(tile);
    return ret;
}

void RiftTerrain::unload_tile(int tx, int ty) {
    for (auto it = chunks_.begin(); it != chunks_.end(); ) {
        if (it->first.tx == tx && it->first.ty == ty) it = chunks_.erase(it);
        else ++it;
    }
    tiles_.erase(TileKeyU64(tx, ty));
}

int RiftTerrain::chunks_per_axis() const noexcept {
    return cfg_.tileSpanMeters / cfg_.chunkSpanMeters;
}

int RiftTerrain::chunk_samples() const noexcept {
    const int base = base_chunk_samples();
    return is_bordered() ? (base + 1) : base;
}

// Y-up canonical mapping: (X, Z) plane, Y is height.
void RiftTerrain::tile_origin_world(int tx, int ty, float& ox, float& oz) const noexcept {
    ox = float(tx * cfg_.tileSpanMeters);
    oz = float(ty * cfg_.tileSpanMeters);
}

void RiftTerrain::chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oz) const noexcept {
    float tox = 0, toz = 0;
    tile_origin_world(tx, ty, tox, toz);
    ox = tox + float(cx * cfg_.chunkSpanMeters);
    oz = toz + float(cy * cfg_.chunkSpanMeters);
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

const TerrainChunk* RiftTerrain::build_chunk_from_tile(const TerrainTile& tile, int cx, int cy) {
    const int cs = chunk_samples();

    const int step = is_bordered() ? (cs - 1) : cs;

    const int x0 = cx * step;
    const int z0 = cy * step;

    if (x0 < 0 || z0 < 0) return nullptr;
    if (x0 + (cs - 1) >= cfg_.tileSamplesX) return nullptr;
    if (z0 + (cs - 1) >= cfg_.tileSamplesZ) return nullptr;

    const std::size_t bps = BytesPerSample(cfg_.sampleType);
    const std::size_t rowBytes = std::size_t(cs) * bps;
    const std::size_t outBytes = std::size_t(cs) * std::size_t(cs) * bps;

    auto chunk = std::make_unique<TerrainChunk>();
    chunk->key = ChunkKey{ tile.key.tx, tile.key.ty, cx, cy };
    chunk->owned.resize(outBytes);

    const int tileW = cfg_.tileSamplesX;

    // Raw storage is row-major: sample(x,z) = data[z * tileW + x]
    for (int rz = 0; rz < cs; ++rz) {
        const int sz = z0 + rz;
        const std::size_t srcIndex = (std::size_t(sz) * std::size_t(tileW) + std::size_t(x0)) * bps;
        const std::size_t dstIndex = std::size_t(rz) * rowBytes;
        std::memcpy(chunk->owned.data() + dstIndex, tile.raw.data() + srcIndex, rowBytes);
    }

    RiftPhys::HeightfieldInfo hf{};
    hf.width = cs; // along world X
    hf.height = cs; // along world Z (grid depth)

    hf.type = cfg_.sampleType;
    hf.data = chunk->owned.data(); // must outlive the Bullet shape

    hf.metersPerSampleX = cfg_.metersPerSample; // X spacing
    hf.metersPerSampleZ = cfg_.metersPerSample; // Z spacing
    hf.metersPerSampleY = 1.0f;                 // vertical scale (keep 1.0 unless you intentionally scale Y)

    hf.minHeight = cfg_.minHeight; // world Y
    hf.maxHeight = cfg_.maxHeight; // world Y

    hf.upAxis = static_cast<int>(WC::kUpAxisIndex); // Y-up

    hf.heightScale = cfg_.heightScale;
    hf.flipQuadEdges = cfg_.flipQuadEdges;

    chunk->hf = hf;

    TerrainChunk* ret = chunk.get();
    chunks_[chunk->key] = std::move(chunk);
    return ret;
}
