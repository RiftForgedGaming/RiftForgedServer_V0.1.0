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

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"

using namespace RF;

static void FAILF(const char* fmt, ...) {
    std::va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::exit(1);
}

static void REQUIRE(bool ok, const char* msg) {
    if (!ok) FAILF("FAIL: %s", msg);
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

    RF::World::Hit hit{};
    if (!world.Raycast(rd, hit)) {
        std::printf("       %s: miss\n", label);
        return false;
    }

    const bool isTerrain = (hit.kind == RF::World::HitKind::Terrain) && RF::Physics::IsTerrainEid(hit.physId.v);
    const std::uint32_t payload = isTerrain ? RF::Physics::TerrainPayload(hit.physId.v) : 0u;

    std::printf("       %s: hit physId=0x%08x (%s payload=%u) pointW=(%.2f,%.2f,%.2f) nW=(%.2f,%.2f,%.2f) frac=%.6f\n",
        label, (unsigned)hit.physId.v, isTerrain ? "TERR" : "DYN ", payload,
        hit.pointW.x, hit.pointW.y, hit.pointW.z,
        hit.normalW.x, hit.normalW.y, hit.normalW.z, hit.fraction
    );
    return true;
}

int main() {
    namespace fs = std::filesystem;

    // 1) World Invariants
    {
        namespace WC = RF::Shared::Physics::WorldCoords;
        REQUIRE(WC::kUpAxisIndex == 1, "Canonical contract: Must be Y-up.");
        REQUIRE(WC::kHandedness == WC::Handedness::Left, "Canonical contract: Must be LH.");
    }

    // 2) Physics & Terrain Boot
    std::unique_ptr<RF::Physics::IRiftPhysics> phys = RF::Physics::MakeBulletPhysics();
    REQUIRE(phys != nullptr, "Physics Factory failed.");

    rterrain_bullet::TerrainConfig tcfg{};
    tcfg.folder = R"(.\data\terrain)";
    tcfg.sampleType = RF::Physics::HeightSampleType::F32;
    tcfg.tileSamplesX = 4097;
    tcfg.tileSamplesZ = 4097;
    tcfg.borderedSamples = true;

    rterrain_bullet::RiftTerrain terrain;
    REQUIRE(terrain.init(tcfg), "Terrain initialization failed.");

    // Folder Listing Check (from old test)
    std::vector<rterrain_bullet::TileKey> tiles;
    terrain.discover_tiles(tiles);
    std::printf("[TEST] Discovered %zu tiles in %s\n", tiles.size(), tcfg.folder.c_str());

    // 3) World Orchestrator
    RF::World::RiftWorld world;
    RF::World::Config wcfg{};
    wcfg.chunkActivateRadiusM = 256.0f;
    wcfg.rebaseThresholdM = 512.0f; // Stress rebasing
    wcfg.rebaseQuantizeM = 1.0f;

    REQUIRE(world.init(wcfg, *phys, terrain), "World Orchestrator init failed.");

    // 4) Simulation Loop
    const float dt = 1.0f / 60.0f;
    float simT = 0.0f;
    RF::Vec3 playerW{ 0.8f, 100.0f, 0.5f };
    const RF::Vec3 velW{ 50.0f, 0.0f, 30.0f };

    RF::Vec3 lastOriginW = world.originW();
    float nextPrint = 0.0f;

    for (int frame = 0; frame < 60 * 10; ++frame) {
        simT += dt;
        playerW = playerW + (velW * dt);

        world.tick(dt, { playerW });

        // Origin Shift Detection
        const RF::Vec3 currentOriginW = world.originW();
        if (RF::VLenSq(currentOriginW - lastOriginW) > 0.001f) {
            std::printf("[REBASE] t=%.3f originW (%.2f,%.2f,%.2f)\n",
                simT, currentOriginW.x, currentOriginW.y, currentOriginW.z);
            lastOriginW = currentOriginW;
        }

        // Periodic Logging & Invariants
        if (simT >= nextPrint) {
            nextPrint += 1.0f;
            RF::Vec3 playerP = world.ToLocal(playerW);

            std::printf("[T=%.1f] playerW=(%.1f, %.1f, %.1f) playerP=(%.1f, %.1f, %.1f)\n",
                simT, playerW.x, playerW.y, playerW.z, playerP.x, playerP.y, playerP.z);

            // Invariant: World -> Local -> World must be zero-loss
            RF::Vec3 reconW = world.ToWorld(playerP);
            REQUIRE(RF::VLenSq(reconW - playerW) < 0.0001f, "Coordinate mapping drift!");

            RaycastAndPrintWorld(world, playerW, playerW + RF::Vec3{ 0, -500, 0 }, "Ray -Y");
        }
    }

    // 5) Final Teardown
    REQUIRE(world.originW().y == 0.0f, "Y-Axis Rebase Violation: Y must stay 0.");

    world.shutdown();
    terrain.shutdown(phys.get());

    std::printf("[TEST] DONE. All deterministic contracts satisfied.\n");
    return 0;
}