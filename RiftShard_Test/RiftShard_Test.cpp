// RiftShard_Test.cpp
#include "pch.h"
#include "include/RiftShard/ShardWorld.hpp"
#include "include/RiftShard/Config.hpp"
#include "include/RiftShared/PhysicsWorld.hpp" // for RF::Transform
#include "include/riftphys-rust/riftphys-rust_api.hpp"

#include <cmath>
#include <iostream>
#include <vector>
#include <chrono>
#include <cstdlib>


static bool RaycastGroundZ(const RiftPhysRust::World& world,
    float x, float y,
    std::uint32_t ignoreBody,
    float& outZ)
{
    RPhysRayQuery q{};
    q.origin = RiftPhysRust::MakeVec3(x, y, 50000.0f);
    q.dir = RiftPhysRust::MakeVec3(0.0f, 0.0f, -1.0f);
    q.max_distance = 100000.0f;
    q.ignore_body = ignoreBody;

    RPhysRayHit hit{};
    if (!world.Raycast(q, hit))
        return false;

    outZ = hit.point.z;
    return true;
}

static constexpr float kCapsuleRadius = 0.75f;
static constexpr float kCapsuleCylH = 1.50f;
static constexpr float kSpawnSkin = 0.10f;

// For current RiftPhys capsule (vertical extent == radius, not radius+halfHeight)
static inline float CapsuleCenterOff() {
    return kCapsuleRadius + kSpawnSkin;
}

namespace rshard {

    // Simple E2E test:
    //  - assumes buildTerrainFromEnv() has already been called
    //  - spawns capsules over [0, worldSize]^2
    //  - verifies snap height via physics raycast
    void DebugCapsuleSnapCoverage(ShardWorld& world,
        float worldSizeMeters,
        float stepMeters)
    {
        std::cout << "[Debug] Capsule snap coverage: size=" << worldSizeMeters
            << " step=" << stepMeters << "\n";

        std::vector<std::uint32_t> spawned;
        spawned.reserve(static_cast<size_t>((worldSizeMeters / stepMeters) *
            (worldSizeMeters / stepMeters)));

        std::uint32_t nextEid = 1;

        // 1) Spawn capsules over a grid in world-space XY
        for (float y = 0.0f; y <= worldSizeMeters; y += stepMeters) {
            for (float x = 0.0f; x <= worldSizeMeters; x += stepMeters) {
                RF::Transform t{};
                t.px = x;
                t.py = y;
                t.pz = 10000.0f; // well above any terrain, we will snap down

                const std::uint32_t eid = nextEid++;
                world.addCapsule(eid, t);
                spawned.push_back(eid);
            }
        }

        // 2) Step each per-tile RiftPhys world once
        world.forEachTile([](ShardWorld::TileSim& T) {
            T.world.Step(1.0f / 60.0f);
            });

        // 3) Validate each capsule's vertical placement
        const float eps = 1e-3f;
        std::size_t okCount = 0;
        std::size_t missCount = 0;
        std::size_t rayMiss = 0;

        for (std::uint32_t eid : spawned) {
            RiftPhysRust::World* tileWorld = world.worldForEid(eid);
            if (!tileWorld) {
                std::cerr << "[Debug] eid=" << eid << " has no tileWorld\n";
                ++missCount;
                continue;
            }

            const std::uint32_t bodyId = world.bodyIdForEid(eid);
            if (!bodyId) {
                std::cerr << "[Debug] eid=" << eid << " has no bodyId\n";
                ++missCount;
                continue;
            }

            RPhysIsometry pose{};
            if (!tileWorld->GetPose(bodyId, pose)) {
                std::cerr << "[Debug] eid=" << eid << " GetPose failed\n";
                ++missCount;
                continue;
            }

            float groundZ = 0.0f;
            if (!RaycastGroundZ(*tileWorld, pose.pos.x, pose.pos.y, bodyId, groundZ)) {
                std::cerr << "[Debug] eid=" << eid
                    << " raycast miss at local("
                    << pose.pos.x << "," << pose.pos.y << ")\n";
                ++rayMiss;
                continue;
            }

            const float dz = pose.pos.z - groundZ;
            const float target = CapsuleCenterOff();
            const float err = std::fabs(dz - target);

            if (err > eps) {
                std::cerr << "[Debug] eid=" << eid
                    << " dz mismatch. dz=" << dz
                    << " expected=" << target
                    << " err=" << err << "\n";
                ++missCount;
            }
            else {
                ++okCount;
            }
        }

        std::cout << "[Debug] Capsule snap coverage done. OK=" << okCount
            << " mismatches=" << missCount
            << " rayMiss=" << rayMiss << "\n";
    }

} // namespace rshard

// ---------- ACTUAL TEST ENTRYPOINT ----------

int main()
{
    using namespace rshard;

#ifdef _MSC_VER
    // Point terrain loader at your 4096x4096 hm_0_0.raw
    _putenv_s("RIFT_TERRAIN_ROOT", ".\\data\\terrains");
    // Optional overrides if you want; defaults already match your setup:
    // _putenv_s("RIFT_TERRAIN_RES", "4096");
    // _putenv_s("RIFT_TERRAIN_MPS", "1");
    // _putenv_s("RIFT_TERRAIN_PATTERN", "hm_{x}_{y}");
#endif

    WorldConfig cfg{};
    cfg.cellMeters = 1024.0f; // 4x4 cells across 4096m
    cfg.haloMeters = 16.0f;

    ShardWorld world;
    world.init(cfg);

    const int tiles = world.buildTerrainFromEnv();
    if (tiles <= 0) {
        std::cerr << "[Test] No terrain tiles loaded, check RIFT_TERRAIN_ROOT and hm_0_0.raw\n";
        return 1;
    }

    std::cout << "[Test] Loaded " << tiles << " terrain tile(s)\n";

    const float worldSizeMeters = 4096.0f; // coverage of hm_0_0.raw in world-space
    const float stepMeters = 64.0f;   // grid spacing, adjust for density

    auto t0 = std::chrono::steady_clock::now();
    DebugCapsuleSnapCoverage(world, worldSizeMeters, stepMeters);
    auto t1 = std::chrono::steady_clock::now();

    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    std::cout << "[Test] Coverage took " << elapsedMs << " ms\n";

    return 0;
}
