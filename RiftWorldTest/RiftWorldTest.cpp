// File: RiftWorldTest.cpp
#define _CRT_SECURE_NO_WARNINGS
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <memory>
#include <vector>
#include <cmath>
#include <filesystem>

#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp" // IsTerrainEid / TerrainPayload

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

static std::size_t ExpectedTileBytes(const rterrain_bullet::TerrainConfig& cfg)
{
    const std::size_t sx = (std::size_t)std::max(0, cfg.tileSamplesX);
    const std::size_t sy = (std::size_t)std::max(0, cfg.tileSamplesY);
    const std::size_t bpp = (cfg.sampleType == RiftPhys::HeightSampleType::F32) ? 4u : 2u;
    return sx * sy * bpp; // assumes no header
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

int main()
{
    namespace fs = std::filesystem;

    // ----------------------------
    // 1) Boot physics
    // ----------------------------
    std::unique_ptr<RiftPhys::IRiftPhysics> phys = RiftPhys::CreateBulletPhysics();
    REQUIRE(phys != nullptr, "CreateBulletPhysics returned null");
    phys->init();

    // ----------------------------
    // 2) Boot terrain
    // ----------------------------
    rterrain_bullet::TerrainConfig tcfg{};

    // Your files are in data\terrains (plural).
    const std::string folderPlural = R"(C:\users\brinn\riftforged\x64\release\data\terrains)";
    const std::string folderSingul = R"(C:\users\brinn\riftforged\x64\release\data\terrain)";

    // Pick the one that exists
    {
        std::error_code ec;
        const bool pluralOk = fs::is_directory(folderPlural, ec);
        const bool singulOk = fs::is_directory(folderSingul, ec);
        tcfg.folder = pluralOk ? folderPlural : (singulOk ? folderSingul : folderPlural);
    }

    tcfg.sampleType = RiftPhys::HeightSampleType::F32;
    tcfg.tileSamplesX = 4097;
    tcfg.tileSamplesY = 4097;
    tcfg.fileHasHeaderWH = false;
    tcfg.borderedSamples = true;

    PrintFolderListing("terrain folder (chosen)", tcfg.folder);
    PrintFolderListing("terrain folder (plural)", folderPlural);
    PrintFolderListing("terrain folder (singular)", folderSingul);

    std::printf("[TEST] expected tile bytes=%zu (type=%s %dx%d header=%d)\n",
        ExpectedTileBytes(tcfg),
        (tcfg.sampleType == RiftPhys::HeightSampleType::F32) ? "F32" : "U16",
        tcfg.tileSamplesX, tcfg.tileSamplesY,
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

    // Validate one tile
    {
        const auto* T = terrain.load_tile(0, 0);
        if (T) {
            std::printf("[TEST] load_tile(0,0) ok bytes=%zu\n", T->raw.size());
            const std::size_t exp = ExpectedTileBytes(tcfg);
            if (T->raw.size() != exp) {
                std::printf("[TEST] WARNING: tile bytes mismatch. expected=%zu got=%zu\n", exp, T->raw.size());
                std::printf("      -> if your hm_ files include a header, set fileHasHeaderWH=true\n");
                std::printf("      -> if your hm_ files are U16, set sampleType=U16 and heightScale appropriately\n");
            }
        }
        else {
            std::printf("[TEST] load_tile(0,0) returned nullptr (file missing or corrupt)\n");
        }
    }

    // ----------------------------
    // 3) Boot state + player
    // ----------------------------
    RF::RiftState state;

    RF::PlayerCreateParams pcp{};
    pcp.owner_id = RF::ClientID{ 1 };
    pcp.name = "WorldTestPlayer";
    pcp.initial_transform = RF::Transform{ 0,0,0, 0.0f }; // local-space spawn
    pcp.archetype_id = RF::ArchetypeID{ 1 };
    pcp.flags = 0;
    pcp.team = 1;

    const RF::EntityID player = state.create_player(pcp);
    std::printf("[TEST] player eid=%u\n", (unsigned)player.v);

    // ----------------------------
    // 4) Boot world sim
    // ----------------------------
    RF::World::RiftWorld world;
    RF::World::Config wcfg{};
    wcfg.chunkActivateRadiusM = 256.0f;
    wcfg.chunkDeactivateRadiusM = 320.0f;
    wcfg.enableHysteresis = true;
    wcfg.rebaseThresholdM = 256.0f; // stress rebasing
    wcfg.rebaseQuantizeM = 0.25f;

    if (!world.init(wcfg, state, *phys, terrain)) {
        std::printf("[TEST] world.init FAILED\n");
        return 1;
    }

    world.set_interest_entities(std::vector<RF::EntityID>{ player });

    // ----------------------------
    // 5) Sim loop
    // ----------------------------
    const float dt = 1.0f / 60.0f;
    float simT = 0.0f;

    RF::Vec3 playerW{ 0.0f, 0.0f, 80.0f };
    const RF::Vec3 velW{ 60.0f, 0.0f, 0.0f };

    RF::Vec3 lastOriginW = world.originW();
    float nextPrint = 0.0f;

    for (int frame = 0; frame < 60 * 30; ++frame) { // 30 seconds
        simT += dt;

        // Move in ABSOLUTE world space
        playerW.x += velW.x * dt;
        playerW.y += velW.y * dt;
        playerW.z += velW.z * dt;

        // Write LOCAL transform (origin-relative)
        const RF::Vec3 playerP = WorldToLocal(playerW, world.originW());

        RF::Transform tLocal{};
        tLocal.px = playerP.x;
        tLocal.py = playerP.y;
        tLocal.pz = playerP.z;
        tLocal.yaw = 0.0f;

        state.set_transform(player, tLocal);

        // Tick world (streams chunks; may rebase; steps physics)
        world.tick(dt);

        // Detect rebase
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

        // Print once per second
        if (simT >= nextPrint) {
            nextPrint += 1.0f;

            const RF::Vec3 originW = world.originW();
            const RF::Vec3 focusP = WorldToLocal(playerW, originW);

            std::printf(
                "[T=%.1f] originW=(%.2f,%.2f,%.2f) playerW=(%.2f,%.2f,%.2f) playerP=(%.2f,%.2f,%.2f)\n",
                simT,
                originW.x, originW.y, originW.z,
                playerW.x, playerW.y, playerW.z,
                focusP.x, focusP.y, focusP.z
            );

            float o3[3] = { focusP.x, focusP.y, focusP.z + 2000.0f };
            float d3[3] = { 0.0f, 0.0f, -1.0f };

            RiftPhys::RayHit hit{};
            const bool ok = phys->raycast(o3, d3, 50000.0f, 0, hit);

            if (ok) {
                const bool isTerrain = RF::Physics::IsTerrainEid(hit.eid);
                const std::uint32_t payload = RF::Physics::TerrainPayload(hit.eid);

                RF::Vec3 hitP{ hit.px, hit.py, hit.pz };
                const RF::Vec3 hitW = LocalToWorld(hitP, originW);

                std::printf("       ray hit eid=%u (%s payload=%u) hitP=(%.2f,%.2f,%.2f) hitW=(%.2f,%.2f,%.2f) n=(%.2f,%.2f,%.2f) frac=%.6f\n",
                    (unsigned)hit.eid,
                    isTerrain ? "TERR" : "DYN ",
                    isTerrain ? payload : 0u,
                    hit.px, hit.py, hit.pz,
                    hitW.x, hitW.y, hitW.z,
                    hit.nx, hit.ny, hit.nz,
                    hit.t
                );

                // Hard assert: terrain must always come back with terrain bit set.
                // (If you later add dynamic bodies, you’ll see DYN here.)
                REQUIRE(isTerrain, "Ray hit returned non-terrain EID; terrain bit contract broken");
            }
            else {
                std::printf("       ray miss\n");
            }
        }
    }

    // ----------------------------
    // 6) Shutdown
    // ----------------------------
    world.shutdown();
    terrain.shutdown();
    phys->shutdown();

    std::printf("[TEST] done.\n");
    return 0;
}
