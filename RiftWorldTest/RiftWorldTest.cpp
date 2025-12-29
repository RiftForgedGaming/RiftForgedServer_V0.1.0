// File: RiftWorldTest.cpp
#define _CRT_SECURE_NO_WARNINGS
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <memory>
#include <vector>
#include <cmath>
#include <filesystem>
#include <algorithm>
#include <cstdint>

// Defuse Windows-style min/max macros that can leak in via transitive includes.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp"     // IsTerrainEid / TerrainPayload
#include "include/RiftShared/Physics/WorldCoords.hpp"    // canonical axis/handedness (sanity)

// Bullet backend factory (your code shows MakeBulletPhysics()).
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"

using namespace RF;

static void FAILF(const char* fmt, ...)
{
    std::va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::exit(1);
}

static void REQUIRE(bool ok, const char* msg)
{
    if (!ok) FAILF("FAIL: %s", msg);
}

static RF::Vec3 WorldToLocal(const RF::Vec3& w, const RF::Vec3& originW) {
    return RF::Vec3{ w.x - originW.x, w.y - originW.y, w.z - originW.z };
}
static RF::Vec3 LocalToWorld(const RF::Vec3& p, const RF::Vec3& originW) {
    return RF::Vec3{ p.x + originW.x, p.y + originW.y, p.z + originW.z };
}

static inline int ClampNonNegInt(int v) noexcept { return (v > 0) ? v : 0; }

static std::size_t ExpectedTileBytes(const rterrain_bullet::TerrainConfig& cfg)
{
    // Terrain grid is X/Z in Y-up canonical.
    const std::size_t sx = (std::size_t)ClampNonNegInt(cfg.tileSamplesX);
    const std::size_t sz = (std::size_t)ClampNonNegInt(cfg.tileSamplesZ);
    const std::size_t bpp = (cfg.sampleType == RiftPhys::HeightSampleType::F32) ? 4u : 2u;
    return sx * sz * bpp; // assumes no header
}

static void PrintFolderListing(const char* label, const std::string& folder)
{
    namespace fs = std::filesystem;
    std::error_code ec;

    std::printf("[TEST] %s: %s\n", label, folder.c_str());
    std::printf("       exists=%d is_dir=%d\n",
        fs::exists(folder, ec) ? 1 : 0,
        fs::is_directory(folder, ec) ? 1 : 0);

    if (!fs::is_directory(folder, ec)) return;

    int shown = 0;
    for (auto& e : fs::directory_iterator(folder, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        const auto p = e.path();
        const auto name = p.filename().string();
        if (name.rfind("hm_", 0) == 0 && p.extension().string() == ".raw") {
            std::printf("       file: %s (%lld bytes)\n",
                name.c_str(),
                (long long)fs::file_size(p, ec));
            if (++shown >= 16) break;
        }
    }
    if (shown == 0) std::printf("       (no hm_#_#.raw files found)\n");
}

static bool RaycastAndPrintWorld(
    const RF::World::RiftWorld& world,
    const RF::Vec3& fromW,
    const RF::Vec3& toW,
    const char* label
) {
    RF::World::RayDesc rd{};
    rd.fromW = fromW;
    rd.toW = toW;
    rd.ignore = RF::kInvalidEID;

    RF::World::Hit hit{};
    const bool ok = world.RaycastWorld(rd, hit);
    if (!ok) {
        std::printf("       %s: miss\n", label);
        return false;
    }

    const bool isTerrain = (hit.kind == RF::World::HitKind::Terrain) && RF::Physics::IsTerrainEid(hit.phys.v);
    const std::uint32_t payload = isTerrain ? RF::Physics::TerrainPayload(hit.phys.v) : 0u;

    std::printf("       %s: hit phys=0x%08x (%s payload=%u) pointW=(%.2f,%.2f,%.2f) nW=(%.2f,%.2f,%.2f) frac=%.6f\n",
        label,
        (unsigned)hit.phys.v,
        isTerrain ? "TERR" : "DYN ",
        payload,
        hit.pointW.x, hit.pointW.y, hit.pointW.z,
        hit.normalW.x, hit.normalW.y, hit.normalW.z,
        hit.fraction
    );

    REQUIRE(isTerrain, "RaycastWorld returned non-terrain hit; terrain-bit contract broken (or you hit a dynamic).");
    return true;
}

int main()
{
    namespace fs = std::filesystem;

    // ----------------------------
    // 0) Canonical axis/handedness sanity (LH + Y-up)
    // ----------------------------
    {
        namespace WC = RF::Shared::Physics::WorldCoords;
        REQUIRE(WC::kUpAxisIndex == 1, "WorldCoords must be Y-up (upAxis=1) for this test.");
        REQUIRE((int)WC::kHandedness == (int)WC::Handedness::Left, "WorldCoords must be Left-handed for this test.");
    }

    // ----------------------------
    // 1) Boot physics
    // ----------------------------
    std::unique_ptr<RiftPhys::IRiftPhysics> phys = RiftPhys::MakeBulletPhysics();
    REQUIRE(phys != nullptr, "MakeBulletPhysics returned null");
    phys->init();

    // ----------------------------
    // 2) Boot terrain
    // ----------------------------
    rterrain_bullet::TerrainConfig tcfg{};

    const std::string folderSingul = R"(C:\users\brinn\riftforged\x64\release\data\terrain)";
    tcfg.folder = folderSingul;

    {
        std::error_code ec;
        REQUIRE(fs::is_directory(folderSingul, ec), "terrain folder not found (singular path).");
    }

    tcfg.sampleType = RiftPhys::HeightSampleType::F32;
    tcfg.tileSamplesX = 4097;
    tcfg.tileSamplesZ = 4097;       // NOTE: X/Z grid
    tcfg.fileHasHeaderWH = false;
    tcfg.borderedSamples = true;

    PrintFolderListing("terrain folder (chosen)", tcfg.folder);
    PrintFolderListing("terrain folder (singular)", folderSingul);

    std::printf("[TEST] expected tile bytes=%zu (type=%s %dx%d header=%d)\n",
        ExpectedTileBytes(tcfg),
        (tcfg.sampleType == RiftPhys::HeightSampleType::F32) ? "F32" : "U16",
        tcfg.tileSamplesX, tcfg.tileSamplesZ,
        tcfg.fileHasHeaderWH ? 1 : 0);

    rterrain_bullet::RiftTerrain terrain;
    if (!terrain.init(tcfg)) {
        std::printf("[TEST] terrain.init FAILED (folder=%s)\n", tcfg.folder.c_str());
        return 1;
    }

    std::vector<rterrain_bullet::TileKey> tiles;
    const bool discOk = terrain.discover_tiles(tiles);
    std::printf("[TEST] discover_tiles ok=%d tiles=%zu\n", discOk ? 1 : 0, tiles.size());
    for (size_t i = 0; i < tiles.size() && i < 8; ++i) {
        std::printf("       tile[%zu] tx=%d ty=%d\n", i, tiles[i].tx, tiles[i].ty);
    }

    // Validate one tile (0,0) if present.
    {
        const auto* T = terrain.load_tile(0, 0);
        if (T) {
            std::printf("[TEST] load_tile(0,0) ok bytes=%zu\n", T->raw.size());
            const std::size_t exp = ExpectedTileBytes(tcfg);
            if (T->raw.size() != exp) {
                std::printf("[TEST] WARNING: tile bytes mismatch. expected=%zu got=%zu\n", exp, T->raw.size());
            }
        }
        else {
            std::printf("[TEST] load_tile(0,0) returned nullptr (file missing or corrupt)\n");
        }
    }

    // ----------------------------
    // 3) Boot world sim
    // ----------------------------
    RF::World::RiftWorld world;
    RF::World::Config wcfg{};
    wcfg.chunkActivateRadiusM = 256.0f;
    wcfg.chunkDeactivateRadiusM = 320.0f;
    wcfg.enableHysteresis = true;
    wcfg.rebaseThresholdM = 256.0f; // stress rebasing
    wcfg.rebaseQuantizeM = 0.25f;

    if (!world.init(wcfg, *phys, terrain)) {
        std::printf("[TEST] world.init FAILED\n");
        return 1;
    }

    // ----------------------------
    // 4) Sim loop (LH + Y-up canonical)
    // ----------------------------
    const float dt = 1.0f / 60.0f;
    float simT = 0.0f;

    // Y-up: ground plane X/Z, vertical is Y.
    RF::Vec3 playerW{ 0.0f, 80.0f, 80.0f };      // 80m up in Y, 80m along Z
    const RF::Vec3 velW{ 60.0f, 0.0f, 25.0f };   // move across X/Z to force streaming

    RF::Vec3 lastOriginW = world.originW();
    float nextPrint = 0.0f;

    for (int frame = 0; frame < 60 * 30; ++frame) { // 30 seconds
        simT += dt;

        // Move in ABSOLUTE world space.
        playerW.x += velW.x * dt;
        playerW.y += velW.y * dt;
        playerW.z += velW.z * dt;

        world.set_interest_world_points(std::vector<RF::Vec3>{ playerW });
        world.tick(dt);

        // Detect rebase.
        {
            const RF::Vec3 o = world.originW();
            if (o.x != lastOriginW.x || o.y != lastOriginW.y || o.z != lastOriginW.z) {
                std::printf("[REBAS] t=%.3f originW (%.2f,%.2f,%.2f) -> (%.2f,%.2f,%.2f)\n",
                    simT,
                    lastOriginW.x, lastOriginW.y, lastOriginW.z,
                    o.x, o.y, o.z);
                lastOriginW = o;
            }
        }

        // Print once per second.
        if (simT >= nextPrint) {
            nextPrint += 1.0f;

            const RF::Vec3 originW = world.originW();
            const RF::Vec3 playerP = WorldToLocal(playerW, originW);

            std::printf(
                "[T=%.1f] originW=(%.2f,%.2f,%.2f) playerW=(%.2f,%.2f,%.2f) playerP=(%.2f,%.2f,%.2f) active_chunks=%zu\n",
                simT,
                originW.x, originW.y, originW.z,
                playerW.x, playerW.y, playerW.z,
                playerP.x, playerP.y, playerP.z,
                world.debug_active_chunk_count()
            );

            // Round-trip invariant.
            {
                const RF::Vec3 reconW = LocalToWorld(WorldToLocal(playerW, originW), originW);
                const float err =
                    std::fabs(reconW.x - playerW.x) +
                    std::fabs(reconW.y - playerW.y) +
                    std::fabs(reconW.z - playerW.z);
                REQUIRE(err < 1e-3f, "World<->Local mapping drifted (originW mapping broken).");
            }

            // Axis probes:
            // -Y should hit in Y-up world (expected).
            const RF::Vec3 fromY = RF::Vec3{ playerW.x, playerW.y + 2000.0f, playerW.z };
            const RF::Vec3 toY = RF::Vec3{ playerW.x, playerW.y - 50000.0f, playerW.z };
            const bool hitY = RaycastAndPrintWorld(world, fromY, toY, "ray -Y (Y-up expected)");

            // -Z is diagnostic for accidental Z-up assumptions.
            const RF::Vec3 fromZ = RF::Vec3{ playerW.x, playerW.y, playerW.z + 2000.0f };
            const RF::Vec3 toZ = RF::Vec3{ playerW.x, playerW.y, playerW.z - 50000.0f };
            const bool hitZ = RaycastAndPrintWorld(world, fromZ, toZ, "ray -Z (Z-up diagnostic)");
            (void)hitZ;

            REQUIRE(hitY, "ray -Y missed: terrain not created/placed where expected (spawn, origin, or heightfield creation failure).");
        }
    }

    // Canonical rebasing rule: do NOT shift Y (up axis).
    REQUIRE(world.originW().y == 0.0f, "originW.y changed; Y-up rebasing must not shift Y.");

    world.shutdown();
    terrain.shutdown();
    phys->shutdown();

    std::printf("[TEST] done.\n");
    return 0;
}
