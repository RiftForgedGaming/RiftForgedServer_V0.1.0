// RiftTerrain-bullet/src/RiftTerrain.cpp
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

bool RiftTerrain::init(const TerrainConfig& cfg) {
    cfg_ = cfg;

    // Basic sanity
    if (cfg_.tileSpanMeters % cfg_.chunkSpanMeters != 0) return false;
    if (cfg_.metersPerSample <= 0.0f) return false;

    // If caller explicitly set tileSamples, respect it.
    // Otherwise, leave 0 and let load_tile() infer.
    // (Do NOT force +1 here; that assumes bordered.)
    // If you *want* default bordered behavior, set cfg.tileSamplesX/Y to 4097 in config.
    if (cfg_.tileSamplesX < 0) cfg_.tileSamplesX = 0;
    if (cfg_.tileSamplesY < 0) cfg_.tileSamplesY = 0;

    if (!fs::exists(cfg_.folder)) return false;
    return true;
}


void RiftTerrain::shutdown() {
    chunks_.clear();
    tiles_.clear();
}

bool RiftTerrain::ParseFilename(const std::string& name, int& outTx, int& outTy) {
    // hm_{tx}_{ty}.raw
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

bool RiftTerrain::validate_tile_bytes(std::size_t bytes) const noexcept {
    const std::size_t samples = std::size_t(cfg_.tileSamplesX) * std::size_t(cfg_.tileSamplesY);
    const std::size_t bps = (cfg_.sampleType == RiftPhys::HeightSampleType::F32) ? 4u : 2u;
    return bytes == samples * bps;
}

const TerrainTile* RiftTerrain::load_tile(int tx, int ty) {
    const std::uint64_t k = TileKeyU64(tx, ty);
    if (auto it = tiles_.find(k); it != tiles_.end()) return it->second.get();

    const std::string path = (fs::path(cfg_.folder) /
        ("hm_" + std::to_string(tx) + "_" + std::to_string(ty) + ".raw")).string();

    std::vector<std::uint8_t> fileBytes;
    if (!load_raw_file(path, fileBytes)) return nullptr;

    const std::size_t bps = (cfg_.sampleType == RiftPhys::HeightSampleType::F32) ? 4u : 2u;

    int w = 0, h = 0;
    std::size_t payloadOffset = 0;

    if (cfg_.fileHasHeaderWH) {
        if (!ReadHeaderWH(fileBytes, w, h)) return nullptr;
        payloadOffset = 8;

        const std::size_t payloadBytes = std::size_t(w) * std::size_t(h) * bps;
        if (fileBytes.size() != payloadOffset + payloadBytes) return nullptr;
    }
    else {
        // Headerless: infer dims from file size if cfg_.tileSamplesX/Y not set.
        const std::size_t payloadBytes = fileBytes.size();
        if (payloadBytes % bps != 0) return nullptr;

        if (cfg_.tileSamplesX > 0 && cfg_.tileSamplesY > 0) {
            w = cfg_.tileSamplesX;
            h = cfg_.tileSamplesY;
            if (payloadBytes != std::size_t(w) * std::size_t(h) * bps) return nullptr;
        }
        else {
            // Auto-detect common case: 4096^2 or 4097^2
            const std::size_t samples = payloadBytes / bps;
            const std::size_t s4096 = 4096ull * 4096ull;
            const std::size_t s4097 = 4097ull * 4097ull;
            if (samples == s4097) { w = 4097; h = 4097; }
            else if (samples == s4096) { w = 4096; h = 4096; }
            else return nullptr;
        }
        payloadOffset = 0;
    }

    // Lock cfg samples if unset
    if (cfg_.tileSamplesX <= 0) cfg_.tileSamplesX = w;
    if (cfg_.tileSamplesY <= 0) cfg_.tileSamplesY = h;

    // Sanity: consistent tile dims across all files
    if (w != cfg_.tileSamplesX || h != cfg_.tileSamplesY) return nullptr;

    auto tile = std::make_unique<TerrainTile>();
    tile->key = TileKey{ tx, ty };

    tile->raw.resize(fileBytes.size() - payloadOffset);
    std::memcpy(tile->raw.data(), fileBytes.data() + payloadOffset, tile->raw.size());

    TerrainTile* ret = tile.get();
    tiles_[k] = std::move(tile);
    return ret;
}


void RiftTerrain::unload_tile(int tx, int ty) {
    const std::uint64_t k = TileKeyU64(tx, ty);

    // Kill chunks first (they reference tile-derived content)
    for (auto it = chunks_.begin(); it != chunks_.end(); ) {
        if (it->first.tx == tx && it->first.ty == ty) it = chunks_.erase(it);
        else ++it;
    }

    tiles_.erase(k);
}

int RiftTerrain::chunks_per_axis() const noexcept {
    return cfg_.tileSpanMeters / cfg_.chunkSpanMeters; // 16
}

int RiftTerrain::chunk_samples() const noexcept {
    const int base = base_chunk_samples();
    return is_bordered() ? (base + 1) : base; // 257 vs 256
}


void RiftTerrain::tile_origin_world(int tx, int ty, float& ox, float& oy) const noexcept {
    ox = float(tx * cfg_.tileSpanMeters);
    oy = float(ty * cfg_.tileSpanMeters);
}

void RiftTerrain::chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oy) const noexcept {
    float tox = 0, toy = 0;
    tile_origin_world(tx, ty, tox, toy);
    ox = tox + float(cx * cfg_.chunkSpanMeters);
    oy = toy + float(cy * cfg_.chunkSpanMeters);
}

const TerrainChunk* RiftTerrain::get_chunk(int tx, int ty, int cx, int cy) {
    const int CPA = chunks_per_axis();
    if (cx < 0 || cy < 0 || cx >= CPA || cy >= CPA) return nullptr;

    const ChunkKey ck{ tx, ty, cx, cy };
    if (auto it = chunks_.find(ck); it != chunks_.end()) {
        return it->second.get();
    }

    const TerrainTile* tile = load_tile(tx, ty);
    if (!tile) return nullptr;

    return build_chunk_from_tile(*tile, cx, cy);
}

const TerrainChunk* RiftTerrain::build_chunk_from_tile(const TerrainTile& tile, int cx, int cy) {

    const int cs = chunk_samples();
    const int step = is_bordered() ? (cs - 1) : cs; // bordered:256, borderless:256
    const int x0 = cx * step;
    const int y0 = cy * step;


    // Inclusive range [x0..x0+256], must be within [0..4096]
    if (x0 < 0 || y0 < 0) return nullptr;
    if (x0 + (cs - 1) >= cfg_.tileSamplesX) return nullptr;
    if (y0 + (cs - 1) >= cfg_.tileSamplesY) return nullptr;

    const std::size_t bps = (cfg_.sampleType == RiftPhys::HeightSampleType::F32) ? 4u : 2u;
    const std::size_t rowBytes = std::size_t(cs) * bps;
    const std::size_t outBytes = std::size_t(cs) * std::size_t(cs) * bps;

    auto chunk = std::make_unique<TerrainChunk>();
    chunk->key = ChunkKey{ tile.key.tx, tile.key.ty, cx, cy };
    chunk->owned.resize(outBytes);

    // Copy row-by-row from tile raw -> chunk owned
    const int tileW = cfg_.tileSamplesX;
    for (int ry = 0; ry < cs; ++ry) {
        const int sy = y0 + ry;
        const std::size_t srcIndex = (std::size_t(sy) * std::size_t(tileW) + std::size_t(x0)) * bps;
        const std::size_t dstIndex = std::size_t(ry) * rowBytes;

        std::memcpy(chunk->owned.data() + dstIndex, tile.raw.data() + srcIndex, rowBytes);
    }

    // Build HeightfieldInfo pointing into owned memory
    RiftPhys::HeightfieldInfo hf{};
    hf.width = cs;
    hf.height = cs;
    hf.type = cfg_.sampleType;
    hf.data = chunk->owned.data();

    hf.metersPerSampleX = cfg_.metersPerSample;
    hf.metersPerSampleY = cfg_.metersPerSample;
    hf.minHeight = cfg_.minHeight;
    hf.maxHeight = cfg_.maxHeight;
    hf.upAxis = cfg_.upAxis;
    hf.heightScale = cfg_.heightScale;
    hf.flipQuadEdges = cfg_.flipQuadEdges;

    chunk->hf = hf;

    TerrainChunk* ret = chunk.get();
    chunks_[chunk->key] = std::move(chunk);
    return ret;
}
