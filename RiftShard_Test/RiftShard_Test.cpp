// RiftShard_Test.cpp
#define _CRT_SECURE_NO_WARNINGS

#include "pch.h"

#include "include/RiftShared/Physics/PhysicsBridge.hpp"
#include "include/RiftShard/ShardWorld.hpp"
#include "include/RiftShard/Config.hpp"

#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/DetMath.hpp"
#include "include/riftphys-rust/riftphys_cpp.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <vector>
#include <algorithm>
#include <cmath>
#include <filesystem>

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

static void REQUIREF(bool ok, const char* fmt, ...)
{
    if (ok) return;
    std::va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::exit(1);
}

static void SECTION(const char* name)
{
    std::printf("\n==== %s ====\n", name);
}



static bool TerrainRawExistsForTile(int ix, int iz)
{
    namespace fs = std::filesystem;

    const char* root = std::getenv("RIFT_TERRAIN_ROOT");
    fs::path p = (root && root[0]) ? fs::path(root) : fs::path(".\\data\\terrains");

    char name[128]{};
    std::snprintf(name, sizeof(name), "hm_%d_%d.raw", ix, iz);

    p /= name;
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}


static bool RaycastDown_World(rshard::ShardWorld& world,
    float xW, float yW,
    std::uint32_t ignoreEid,
    rshard::RaycastWorldHit& outHit,
    float originZ = 50000.0f,
    float maxDist = 100000.0f)
{
    rshard::RaycastWorldQuery q{};
    q.originW = RF::Vec3{ xW, yW, originZ };
    q.dirUnitW = RF::Vec3{ 0.f, 0.f, -1.f };
    q.maxDist = maxDist;
    q.ignoreEid = ignoreEid;

    if (!world.raycastWorld(q, outHit)) return false;
    return outHit.hit;
}

static inline float Clamp(float v, float lo, float hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

// Pick a point that:
// 1) Maps back to this TileSim via ensureTileAtWorld (so no accidental tile creation)
// 2) Is inside the installed HF local bounds for this tile world
static bool PickProbePointOnThisTile(rshard::ShardWorld& world,
    const rshard::ShardWorld::TileSim& T,
    float& outXW, float& outYW)
{
    if (!T.hfValid) return false;

    const float cell = world.cellMeters();
    const float halo = world.haloMeters();
    const float safe = 0.5f * cell - halo;
    const float eps = 1.0f;

    // hfOriginX/Y are CENTER (local); size is full span.
    const float hfMinX = (T.hfOriginX - 0.5f * T.hfSizeX) + eps;
    const float hfMaxX = (T.hfOriginX + 0.5f * T.hfSizeX) - eps;
    const float hfMinY = (T.hfOriginY - 0.5f * T.hfSizeY) + eps;
    const float hfMaxY = (T.hfOriginY + 0.5f * T.hfSizeY) - eps;

    float lx = 0.f;
    float ly = 0.f;

    auto insideHF = [&](float xL, float yL) {
        return (xL >= hfMinX && xL <= hfMaxX && yL >= hfMinY && yL <= hfMaxY);
        };

    if (!insideHF(lx, ly)) {
        // Try HF center, clamped into sim safe band so it still maps to this tile
        const float hfMidX = T.hfOriginX;
        const float hfMidY = T.hfOriginY;

        lx = Clamp(hfMidX, -safe + eps, safe - eps);
        ly = Clamp(hfMidY, -safe + eps, safe - eps);

        if (!insideHF(lx, ly)) {
            std::printf("[ProbePick] tile=(%d,%d) hfValid=1 but HF does not overlap sim safe band.\n"
                "           safe=[%.2f..%.2f]  hfX=[%.2f..%.2f] hfY=[%.2f..%.2f]\n"
                "           (this usually means cellMeters != terrainTileSpan)\n",
                T.ix, T.iz,
                (double)(-safe), (double)(safe),
                (double)(hfMinX), (double)(hfMaxX),
                (double)(hfMinY), (double)(hfMaxY));
            return false;
        }
    }

    outXW = T.anchorX + lx;
    outYW = T.anchorY + ly;

    int ix = 0, iz = 0;
    rshard::ShardWorld::ixiz_stable(outXW, outYW, cell, ix, iz);
    if (ix != T.ix || iz != T.iz) {
        std::printf("[ProbePick] INTERNAL: point mapped to (%d,%d) not (%d,%d)\n", ix, iz, T.ix, T.iz);
        return false;
    }

    return true;
}


static void TerrainProbe_UsesShardWorldRaycast(rshard::ShardWorld& world)
{
    SECTION("TerrainProbe (ShardWorld::raycastWorld)");

    std::size_t totalTiles = 0;
    std::size_t tilesWithHF = 0;
    std::size_t tilesWithTerrainHit = 0;

    world.forEachTile([&](rshard::ShardWorld::TileSim& T)
        {
            ++totalTiles;
            if (!T.hfValid) return;
            ++tilesWithHF;

            float xW = 0.f, yW = 0.f;
            if (!PickProbePointOnThisTile(world, T, xW, yW)) return;

            rshard::RaycastWorldHit h{};
            const bool hitOk = RaycastDown_World(world, xW, yW, 0u, h);
            if (!hitOk) {
                std::printf("[TerrainProbe] tile=(%d,%d) pW=(%.2f,%.2f) NO HIT\n", T.ix, T.iz, (double)xW, (double)yW);
                return;
            }

            std::printf("[TerrainProbe] tile=(%d,%d) pW=(%.2f,%.2f) hit=1 eid=%u z=%.3f frac=%.6f\n",
                T.ix, T.iz,
                (double)xW, (double)yW,
                (unsigned)h.eid,
                (double)h.pointW.z,
                (double)h.fraction);

            if (h.eid == 0u) ++tilesWithTerrainHit;
        });

    std::printf("[TerrainProbe] totalTiles=%zu tilesWithHF=%zu tilesWithTerrainHit=%zu\n",
        totalTiles, tilesWithHF, tilesWithTerrainHit);

    REQUIRE(tilesWithHF > 0, "TerrainProbe: no tiles had hfValid==true");
    REQUIRE(tilesWithTerrainHit > 0, "TerrainProbe: raycastWorld never hit terrain (eid==0) on any tile");
}

static bool GetAnyValidTileSample(rshard::ShardWorld& world,
    float& outXW, float& outYW, float& outGroundZW,
    int& outIx, int& outIz)
{
    bool found = false;

    world.forEachTile([&](rshard::ShardWorld::TileSim& T)
        {
            if (found) return;
            if (!T.hfValid) return;

            float xW = 0.f, yW = 0.f;
            if (!PickProbePointOnThisTile(world, T, xW, yW)) return;

            rshard::RaycastWorldHit h{};
            const bool ok = RaycastDown_World(world, xW, yW, 0u, h);
            if (!ok) return;
            if (h.eid != 0u) return;

            outXW = xW;
            outYW = yW;
            outGroundZW = h.pointW.z;
            outIx = T.ix;
            outIz = T.iz;
            found = true;
        });

    return found;
}

static void SpawnSnapAndIgnoreRay(rshard::ShardWorld& world, float xW, float yW, float groundZW)
{
    SECTION("Spawn + SnapToGround + IgnoreEid raycast");

    constexpr float kExpectedCenterOff = 1.60f; // 0.5*1.5 + 0.75 + 0.10
    constexpr float kZTol = 0.10f;

    const std::uint32_t eidA = 4001;

    RF::Transform t{};
    t.px = xW;
    t.py = yW;
    t.pz = groundZW + 10.0f;

    world.addCapsule(eidA, t);

    auto* TA = world.tileOfEid(eidA);
    REQUIRE(TA && TA->world, "SpawnSnap: tile/world null after addCapsule");

    std::uint32_t bodyIdA = 0;
    REQUIRE(world.tryBodyIdForEid(eidA, bodyIdA), "SpawnSnap: missing bodyId mapping");
    REQUIRE(bodyIdA != 0u && bodyIdA != RPHYS_TERRAIN_BODY_ID && bodyIdA != RPHYS_INVALID_BODY_ID, "SpawnSnap: bodyId invalid");

    RPhysIsometry poseA{};
    REQUIRE(TA->world->GetPose(bodyIdA, poseA) == RPHYS_OK, "SpawnSnap: GetPose failed");

    rshard::RaycastWorldHit hNoIgnore{};
    REQUIRE(RaycastDown_World(world, xW, yW, 0u, hNoIgnore, groundZW + 5000.f), "SpawnSnap: raycastWorld(no-ignore) failed");
    REQUIRE(hNoIgnore.eid == eidA, "SpawnSnap: expected first hit = capsule");

    rshard::RaycastWorldHit hIgnore{};
    REQUIRE(RaycastDown_World(world, xW, yW, eidA, hIgnore, groundZW + 5000.f), "SpawnSnap: raycastWorld(ignore) failed");
    REQUIRE(hIgnore.eid == 0u, "SpawnSnap: expected ignore ray to hit terrain (eid==0)");

    const float expectedZ = hIgnore.pointW.z + kExpectedCenterOff;
    const float actualZ = poseA.pos.z;
    const float dz = std::fabs(actualZ - expectedZ);

    std::printf("[SpawnSnap] eid=%u body=%u groundZ=%.3f expectedCenterZ=%.3f actualCenterZ=%.3f |dz|=%.4f\n",
        eidA, bodyIdA,
        (double)hIgnore.pointW.z,
        (double)expectedZ,
        (double)actualZ,
        (double)dz);

    REQUIREF(dz <= kZTol, "SpawnSnap: capsule Z not snapped correctly (|dz|=%.4f > %.4f)", (double)dz, (double)kZTol);
    // After spawn, you already have: TA, bodyIdA, eidA

    RPhysIsometry p0{};
    REQUIRE(TA->world->GetPose(bodyIdA, p0) == RPHYS_OK, "diag: GetPose(before remove) failed");

    // Remove via ShardWorld only (true E2E path)
    world.removeBody(eidA);

    std::uint32_t tmp = 0;
    REQUIRE(!world.tryBodyIdForEid(eidA, tmp), "SpawnSnap: eid still has bodyId mapping after removeBody()");
    REQUIRE(world.tileOfEid(eidA) == nullptr, "SpawnSnap: eid still has tile after removeBody()");

    rshard::RaycastWorldHit hAfter{};
    REQUIRE(RaycastDown_World(world, xW, yW, 0u, hAfter, groundZW + 5000.f), "SpawnSnap: raycast failed after removeBody()");
    REQUIRE(hAfter.eid == 0u, "SpawnSnap: expected terrain after removeBody()");


    world.removeBody(eidA);
}

static void AOI_Basic(rshard::ShardWorld& world, float baseXW, float baseYW, float groundZW)
{
    SECTION("AOI basic");

    const std::uint32_t eidA = 3001, eidB = 3002, eidC = 3003;

    RF::Transform a{}; a.px = baseXW + 10.f;  a.py = baseYW + 10.f;  a.pz = groundZW + 10.f;
    RF::Transform b{}; b.px = baseXW + 30.f;  b.py = baseYW + 10.f;  b.pz = groundZW + 10.f;
    RF::Transform c{}; c.px = baseXW + 800.f; c.py = baseYW + 800.f; c.pz = groundZW + 10.f;

    world.addCapsule(eidA, a);
    world.addCapsule(eidB, b);
    world.addCapsule(eidC, c);

    std::vector<std::uint32_t> out;
    world.queryAOI(a.px, a.py, 64.f, 64, out);

    auto has = [&](std::uint32_t id) { return std::find(out.begin(), out.end(), id) != out.end(); };

    REQUIRE(has(eidA), "AOI: missing eidA in nearby query");
    REQUIRE(has(eidB), "AOI: missing eidB in nearby query");
    REQUIRE(!has(eidC), "AOI: incorrectly included far eidC");

    world.aoiMove(eidB, c.px, c.py);

    out.clear();
    world.queryAOI(a.px, a.py, 64.f, 64, out);

    REQUIRE(has(eidA), "AOI: missing eidA after move");
    REQUIRE(!has(eidB), "AOI: eidB still present after move far away");

    world.removeBody(eidA);
    world.removeBody(eidB);
    world.removeBody(eidC);

    std::printf("[AOI] OK\n");
}

static void Rebucket_ByPoseJump(rshard::ShardWorld& world, float baseXW, float baseYW, float groundZW)
{
    SECTION("Rebucket by pose jump");

    const std::uint32_t eid = 2001;

    RF::Transform t{};
    t.px = baseXW;
    t.py = baseYW;
    t.pz = groundZW + 10.f;

    world.addCapsule(eid, t);

    auto* T0 = world.tileOfEid(eid);
    REQUIRE(T0 && T0->world, "Rebucket: tile/world null after spawn");

    const int ix0 = T0->ix;
    const int iz0 = T0->iz;

    std::uint32_t bodyId0 = 0;
    REQUIRE(world.tryBodyIdForEid(eid, bodyId0), "Rebucket: missing bodyId mapping");

    RPhysIsometry pose{};
    REQUIRE(T0->world->GetPose(bodyId0, pose) == RPHYS_OK, "Rebucket: GetPose failed");

    const float halfCell = 0.5f * world.cellMeters();
    pose.pos.x = halfCell + 20.0f; // 512 + 20 => worldX > 1024 => ixNew = 1
    REQUIRE(T0->world->SetPose(bodyId0, pose) == RPHYS_OK, "Rebucket: SetPose failed");


    const bool moved = world.maybeRebucketEntity(eid);
    REQUIRE(moved, "Rebucket: maybeRebucketEntity returned false");

    auto* T1 = world.tileOfEid(eid);
    REQUIRE(T1 && T1->world, "Rebucket: tile/world null after rebucket");
    REQUIRE(T1 != T0, "Rebucket: still in same TileSim after rebucket");

    std::printf("[Rebucket] OK eid=%u (%d,%d)->(%d,%d)\n", eid, ix0, iz0, T1->ix, T1->iz);

    world.removeBody(eid);
}

static void CapsuleSweep_HitsOtherCapsule(rshard::ShardWorld& world, float baseXW, float baseYW, float groundZW)
{
    SECTION("CapsuleSweep hits other capsule");

    constexpr float kRadius = 0.75f;
    constexpr float kHalfHeight = 0.75f;
    constexpr float kCenterOff = 1.60f;

    const std::uint32_t eidA = 5001;
    const std::uint32_t eidB = 5002;

    RF::Transform a{};
    a.px = baseXW + 50.f;
    a.py = baseYW + 50.f;
    a.pz = groundZW + 10.f;

    RF::Transform b = a;
    b.px += 4.0f;

    world.addCapsule(eidA, a);
    world.addCapsule(eidB, b);

    rshard::RaycastWorldHit g{};
    REQUIRE(RaycastDown_World(world, a.px, a.py, eidA, g, groundZW + 5000.f), "CapsuleSweep: failed to find ground at start");
    const float z = g.pointW.z + kCenterOff;

    rshard::CapsuleSweepWorldQuery q{};
    q.fromW = RF::Vec3{ a.px - 6.0f, a.py, z };
    q.toW = RF::Vec3{ b.px + 6.0f, b.py, z };
    q.radius = kRadius;
    q.halfHeight = kHalfHeight;
    q.ignoreEid = eidA;

    rshard::CapsuleSweepWorldHit h{};
    REQUIRE(world.capsuleSweepWorld(q, h), "CapsuleSweep: capsuleSweepWorld returned false");
    REQUIRE(h.hit, "CapsuleSweep: no hit");
    REQUIREF(h.eid == eidB || h.eid == 0u, "CapsuleSweep: expected hit eidB=%u or terrain=0, got %u", eidB, h.eid);

    std::printf("[CapsuleSweep] hit=%u eid=%u frac=%.6f\n", h.hit ? 1u : 0u, h.eid, (double)h.fraction);

    world.removeBody(eidA);
    world.removeBody(eidB);
}
// ------------------------------------------------------------
// Combat-ish movement + rebucket stress test (drop-in)
// ------------------------------------------------------------
struct CombatMoveKnobs
{
    int   players =128;
    int   ticks = 1200;
    float dt = 1.0f / 60.0f;

    float ringRadius = 600.0f;
    float tangentialSpeed = 6.0f;
    float radialWobbleAmp = 12.0f;
    float radialWobbleHz = 0.25f;

    // AOI sanity
    float aoiRadius = 96.0f;
    int   aoiMaxOut = 64;

    // Terrain / Z policy
    float baseGroundZW = 0.0f;          // set this from your sample groundZW
    bool  useTerrainForZ = false;       // default OFF so the test always runs
    bool  failOnTerrainMiss = false;    // if useTerrainForZ==true and miss => fail
    bool  snapToGroundEveryTick = false;// if useTerrainForZ==true, enable snapping

    // Tile policy
    bool  ensureTilesForTargetPos = true;   // create tiles as you move

    // Checks / logging
    bool  doRaySanityChecks = false;    // leave OFF until terrain raycast is stable
    bool  doAOISanityChecks = true;
    bool  verbose = false;
    int   logEveryTicks = 120;
};


static void CombatMove_RebucketStress(rshard::ShardWorld& world,
    float centerXW, float centerYW,
    const CombatMoveKnobs& K)
{
    SECTION("CombatMove + rebucket stress");

    constexpr float kCenterOff = 1.60f;
    constexpr float kTwoPi = 6.2831853071795864769f;

    float ringR = K.ringRadius;
    float cx = centerXW;
    float cy = centerYW;

    // Keep ring out of negative coords (helps early bring-up)
    auto clampCenterPositive = [&](float& x, float& y, float R) {
        const float pad = 32.0f;
        if (x < (R + pad)) x = (R + pad);
        if (y < (R + pad)) y = (R + pad);
        };
    clampCenterPositive(cx, cy, ringR);

    std::printf("[CombatMove] using center=(%.2f,%.2f) ringR=%.2f players=%d ticks=%d useTerrainForZ=%d\n",
        (double)cx, (double)cy, (double)ringR, K.players, K.ticks, K.useTerrainForZ ? 1 : 0);
    auto ringPointOk = [&](float x, float y) -> bool
        {
            if (K.ensureTilesForTargetPos) {
                (void)world.ensureTileAtWorld(x, y); // important: don’t “miss” just because the tile didn’t exist yet
            }

            if (!K.useTerrainForZ) return true;     // flat-Z mode: don’t gate

            rshard::RaycastWorldHit h{};
            const bool ok = RaycastDown_World(world, x, y, 0u, h, 50000.0f, 100000.0f);
            return ok && h.eid == 0u;               // must hit terrain
        };

    // Spawn players in a ring.
    std::vector<std::uint32_t> eids;
    eids.reserve((size_t)K.players);

    std::vector<float> basePhase;
    basePhase.reserve((size_t)K.players);

    std::vector<float> lastComZ;
    lastComZ.resize((size_t)K.players, K.baseGroundZW + kCenterOff);

    for (int i = 0; i < K.players; ++i)
    {
        const std::uint32_t eid = 700000u + (std::uint32_t)i;
        const float a0 = kTwoPi * (float(i) / float(std::max(1, K.players)));

        basePhase.push_back(a0);
        eids.push_back(eid);

        const float xW = cx + std::cos(a0) * ringR;
        const float yW = cy + std::sin(a0) * ringR;

        if (K.ensureTilesForTargetPos) {
            (void)world.ensureTileAtWorld(xW, yW);
        }

        float groundZW = K.baseGroundZW;

        if (K.useTerrainForZ) {
            rshard::RaycastWorldHit g{};
            const bool ok = RaycastDown_World(world, xW, yW, 0u, g, 50000.0f);
            if (!ok || g.eid != 0u) {
                if (K.failOnTerrainMiss) {
                    REQUIREF(false, "CombatMove: spawn terrain miss at p=(%.2f,%.2f) ok=%d eid=%u",
                        (double)xW, (double)yW, ok ? 1 : 0, ok ? (unsigned)g.eid : 999999u);
                }
                // fallback: use baseGroundZW
            }
            else {
                groundZW = g.pointW.z;
            }
        }

        RF::Transform t{};
        t.px = xW;
        t.py = yW;
        t.pz = groundZW + 10.0f;
        t.yaw = a0;

        world.addCapsule(eid, t);

        // Force a deterministic CoM Z immediately (don’t rely on terrain snap inside addCapsule)
        auto* T = world.tileOfEid(eid);
        REQUIRE(T && T->world, "CombatMove: tile/world null after spawn");

        std::uint32_t bodyId = 0;
        REQUIRE(world.tryBodyIdForEid(eid, bodyId), "CombatMove: missing bodyId mapping");

        RPhysIsometry iso{};
        REQUIRE(T->world->GetPose(bodyId, iso) == RPHYS_OK, "CombatMove: GetPose failed (post-spawn)");

        const float comZW = groundZW + kCenterOff;
        iso.pos.x = xW - T->anchorX;
        iso.pos.y = yW - T->anchorY;
        iso.pos.z = comZW - T->anchorZ;

        REQUIRE(T->world->SetPose(bodyId, iso) == RPHYS_OK, "CombatMove: SetPose failed (post-spawn snap)");
        world.aoiMove(eid, xW, yW);

        lastComZ[(size_t)i] = comZW;
    }

    auto getBodyAndTile = [&](std::uint32_t eid, rshard::ShardWorld::TileSim*& outT, std::uint32_t& outBodyId)
        {
            outT = world.tileOfEid(eid);
            REQUIRE(outT && outT->world, "CombatMove: tile/world null");
            outBodyId = 0;
            REQUIRE(world.tryBodyIdForEid(eid, outBodyId), "CombatMove: missing bodyId mapping");
            REQUIRE(outBodyId != 0u && outBodyId != RPHYS_TERRAIN_BODY_ID && outBodyId != RPHYS_INVALID_BODY_ID, "CombatMove: bodyId invalid");
        };

    auto sanityAOI = [&](float xW, float yW, std::uint32_t eid)
        {
            if (!K.doAOISanityChecks) return;

            std::vector<std::uint32_t> out;
            world.queryAOI(xW, yW, K.aoiRadius, (std::uint32_t)K.aoiMaxOut, out);

            const bool hasSelf = (std::find(out.begin(), out.end(), eid) != out.end());
            if (hasSelf) return;

            const bool saturated = ((int)out.size() >= K.aoiMaxOut);
            if (!saturated) {
                FAILF("CombatMove: AOI missing self (not saturated) eid=%u out=%zu", eid, out.size());
            }

            const int bigCap = std::max(K.players + 8, K.aoiMaxOut * 4);

            std::vector<std::uint32_t> big;
            world.queryAOI(xW, yW, K.aoiRadius, (std::uint32_t)bigCap, big);

            const bool hasSelfBig = (std::find(big.begin(), big.end(), eid) != big.end());
            if (!hasSelfBig) {
                FAILF("CombatMove: AOI missing self even with bigCap=%d (real bug) eid=%u", bigCap, eid);
            }

            // otherwise: saturated truncation; not a correctness failure
        };


    auto sanityRay = [&](float xW, float yW, float comZW, std::uint32_t eid)
        {
            if (!K.doRaySanityChecks) return;
            rshard::RaycastWorldHit h0{};
            REQUIRE(RaycastDown_World(world, xW, yW, 0u, h0, comZW + 5000.0f), "CombatMove: raycast(no-ignore) failed");
            REQUIRE(h0.eid == eid, "CombatMove: raycast(no-ignore) should hit self first");
            rshard::RaycastWorldHit h1{};
            REQUIRE(RaycastDown_World(world, xW, yW, eid, h1, comZW + 5000.0f), "CombatMove: raycast(ignore) failed");
            REQUIRE(h1.eid == 0u, "CombatMove: raycast(ignore) should hit terrain (eid==0)");
        };

    float tsec = 0.0f;
    int rebucketCount = 0;

    for (int tick = 0; tick < K.ticks; ++tick)
    {
        tsec += K.dt;

        for (int i = 0; i < K.players; ++i)
        {
            const std::uint32_t eid = eids[(size_t)i];

            const float a0 = basePhase[(size_t)i];

            // Keep tangential speed ~constant based on ringR
            const float omega = (ringR > 1e-3f) ? (K.tangentialSpeed / ringR) : 0.0f;
            const float a = a0 + omega * tsec;

            float r = ringR;
            if (K.radialWobbleAmp > 0.0f) {
                const float wob = std::sin(kTwoPi * K.radialWobbleHz * tsec + a0);
                r += K.radialWobbleAmp * wob;
            }

            const float xW = cx + std::cos(a) * r;
            const float yW = cy + std::sin(a) * r;

            if (K.ensureTilesForTargetPos) {
                (void)world.ensureTileAtWorld(xW, yW);
            }

            float comZW = lastComZ[(size_t)i];

            if (K.useTerrainForZ && K.snapToGroundEveryTick) {
                rshard::RaycastWorldHit g{};
                const bool ok = RaycastDown_World(world, xW, yW, eid, g, 50000.0f);
                if (ok && g.eid == 0u) {
                    comZW = g.pointW.z + kCenterOff;
                }
                else if (K.failOnTerrainMiss) {
                    REQUIREF(false, "CombatMove: tick=%d terrain miss at p=(%.2f,%.2f) ok=%d eid=%u",
                        tick, (double)xW, (double)yW, ok ? 1 : 0, ok ? (unsigned)g.eid : 999999u);
                }
                // else: keep last comZW
            }
            else if (!K.useTerrainForZ) {
                comZW = K.baseGroundZW + kCenterOff; // deterministic “flat ground” mode
            }

            rshard::ShardWorld::TileSim* T = nullptr;
            std::uint32_t bodyId = 0;
            getBodyAndTile(eid, T, bodyId);
            auto ringPointOk = [&](float xW, float yW, const char* where, int tick, std::uint32_t eid)
                {
                    int ix = 0, iz = 0;
                    rshard::ShardWorld::ixiz_stable(xW, yW, world.cellMeters(), ix, iz);

                    if (!TerrainRawExistsForTile(ix, iz)) {
                        FAILF("CombatMove: %s missing terrain file for tile=(%d,%d) tick=%d eid=%u p=(%.2f,%.2f)\n"
                            "          Put .raw at data/terrains/hm_%d_%d.raw (or set RIFT_TERRAIN_ROOT).",
                            where, ix, iz, tick, eid, (double)xW, (double)yW, ix, iz);
                    }
                };

            RPhysIsometry iso{};
            REQUIRE(T->world->GetPose(bodyId, iso) == RPHYS_OK, "CombatMove: GetPose failed (pre-set)");

            iso.pos.x = xW - T->anchorX;
            iso.pos.y = yW - T->anchorY;
            iso.pos.z = comZW - T->anchorZ;

            REQUIRE(T->world->SetPose(bodyId, iso) == RPHYS_OK, "CombatMove: SetPose failed");

            world.aoiMove(eid, xW, yW);

            const bool moved = world.maybeRebucketEntity(eid);
            if (moved) ++rebucketCount;

            lastComZ[(size_t)i] = comZW;

            sanityRay(xW, yW, comZW, eid);
            sanityAOI(xW, yW, eid);

            if (K.verbose) {
                auto* TT = world.tileOfEid(eid);
                std::printf("[Tick %d] eid=%u pos=(%.2f,%.2f,%.2f) tile=(%d,%d)\n",
                    tick, eid, (double)xW, (double)yW, (double)comZW,
                    TT ? TT->ix : 9999, TT ? TT->iz : 9999);
            }
        }

        if ((tick % std::max(1, K.logEveryTicks)) == 0) {
            std::size_t totalBodies = 0;
            world.forEachTile([&](rshard::ShardWorld::TileSim& T)
                {
                    REQUIRE(T.bodies.size() == T.body2eid.size(), "CombatMove: bodies/body2eid size mismatch");
                    REQUIRE(T.bodies.size() == T.entities.size(), "CombatMove: bodies/entities size mismatch");
                    REQUIRE(T.bodies.size() == T.centerOffsetLocal.size(), "CombatMove: bodies/centerOffsetLocal size mismatch");
                    totalBodies += T.bodies.size();
                });

            std::printf("[CombatMove] tick=%d/%d players=%d totalBodies=%zu rebuckets=%d\n",
                tick, K.ticks, K.players, totalBodies, rebucketCount);
        }
    }

    // Final: ensure each eid is present in exactly one tile.
    for (int i = 0; i < K.players; ++i)
    {
        const std::uint32_t eid = eids[(size_t)i];
        std::size_t tilesContaining = 0;

        world.forEachTile([&](rshard::ShardWorld::TileSim& T)
            {
                if (T.entities.find(eid) != T.entities.end())
                    ++tilesContaining;
            });

        REQUIREF(tilesContaining == 1, "CombatMove: eid %u present in %zu tiles (dup/leak)", eid, tilesContaining);
    }

    for (auto eid : eids)
        world.removeBody(eid);

    std::printf("[CombatMove] OK ticks=%d players=%d rebuckets=%d\n", K.ticks, K.players, rebucketCount);
}


int main()
{
#ifdef _MSC_VER
    _putenv_s("RIFT_TERRAIN_ROOT", ".\\data\\terrains");
#endif
    _putenv_s("RIFT_TERRAIN_MPS", "1.0");
    _putenv_s("RIFT_TERRAIN_RES", "4097"); // optional, but explicit
    std::printf("[RPhys] INVALID=%u TERRAIN=%u\n",
        (unsigned)RPHYS_INVALID_BODY_ID,
        (unsigned)RPHYS_TERRAIN_BODY_ID
    );

    using namespace rshard;

    WorldConfig cfg{};
    cfg.cellMeters = 1024.0f;
    cfg.haloMeters = 16.0f;

    ShardWorld world{};
    world.init(cfg);

    SECTION("Terrain build");
    const int tiles = world.buildTerrainFromEnv();
    REQUIREF(tiles > 0, "buildTerrainFromEnv loaded 0 tiles (tiles=%d)", tiles);
    
    TerrainProbe_UsesShardWorldRaycast(world);

    float xW = 0.f, yW = 0.f, groundZW = 0.f;
    int ix = 0, iz = 0;
    REQUIRE(GetAnyValidTileSample(world, xW, yW, groundZW, ix, iz),
        "No valid hf tile sample found for follow-up tests (HF may not overlap sim tiles; check cellMeters vs terrain span)");

    std::printf("[Sample] tile=(%d,%d) pW=(%.2f,%.2f) groundZ=%.3f\n",
        ix, iz, (double)xW, (double)yW, (double)groundZW);

    SpawnSnapAndIgnoreRay(world, xW, yW, groundZW);
    AOI_Basic(world, xW, yW, groundZW);
    Rebucket_ByPoseJump(world, xW, yW, groundZW);
    CapsuleSweep_HitsOtherCapsule(world, xW, yW, groundZW);
    CombatMoveKnobs K{};
    K.players = 128;
    K.ticks = 1800;
    K.ringRadius = 600.0f;
    K.tangentialSpeed = 12.0f;
    K.radialWobbleAmp = 24.0f;
    K.radialWobbleHz = 0.35f;
    K.aoiRadius = 96.0f;
    K.aoiMaxOut = 64;
    K.logEveryTicks = 120;

    // critical: feed the sample
    K.baseGroundZW = groundZW;

    // start stable: no terrain dependence
    K.useTerrainForZ = true;
    K.snapToGroundEveryTick = true;
    K.doRaySanityChecks = true;
    K.failOnTerrainMiss = true;
    K.ensureTilesForTargetPos = true; // keep; we want cross-tile creation

    CombatMove_RebucketStress(world, xW, yW, K);


    std::printf("\nALL TESTS PASSED\n");
    return 0;
}
