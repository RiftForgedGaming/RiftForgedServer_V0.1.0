// RiftShard-bullet_test.cpp
#define _CRT_SECURE_NO_WARNINGS
#include "pch.h"

// NOTE: ShardWorld keeps some useful helpers private (tileOfEid).
// For tests only, we temporarily expose private to access tileOfEid().
#include "include/RiftShard-bullet/ShardWorld.hpp"


#include "include/RiftShard-bullet/Config.hpp"
#include "include/RiftShared/Math.hpp"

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

static inline int env_i(const char* name, int defv)
{
    const char* s = std::getenv(name);
    if (!s || !s[0]) return defv;
    return std::atoi(s);
}

static inline float Clamp(float v, float lo, float hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

// World -> terrain tile coords (hm_tx_ty.raw) using terrain tileSpanMeters (4096 in your env)
static inline void TerrainTileFromWorld(float xW, float yW, int tileSpanMeters, int& outTx, int& outTy)
{
    const float inv = 1.0f / float(std::max(1, tileSpanMeters));
    outTx = (int)std::floor(xW * inv);
    outTy = (int)std::floor(yW * inv);
}

static bool TerrainRawExistsForTerrainTile(int tx, int ty)
{
    namespace fs = std::filesystem;

    const char* root = std::getenv("RIFT_TERRAIN_ROOT");
    fs::path p = (root && root[0]) ? fs::path(root) : fs::path(".\\data\\terrains");

    char name[128]{};
    std::snprintf(name, sizeof(name), "hm_%d_%d.raw", tx, ty);
    p /= name;

    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

static inline bool IsTerrainEid(std::uint32_t eid)
{
    return (eid & rshard::kEidTerrainBase) != 0u;
}

// Convenience: raycast straight down using ShardWorld's world-space API.
static bool RaycastDown_World(
    rshard::ShardWorld& world,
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

// Pick a point that should map back to this tile (avoid boundaries / halo).
static bool PickProbePointOnThisTile(
    const rshard::ShardWorld& world,
    const rshard::ShardWorld::TileSim& T,
    float& outXW, float& outYW)
{
    const float cell = world.cellMeters();
    const float halo = world.haloMeters();
    const float safe = 0.5f * cell - halo;
    const float eps = 2.0f;

    float lx = 0.f;
    float ly = 0.f;

    lx = Clamp(lx, -safe + eps, safe - eps);
    ly = Clamp(ly, -safe + eps, safe - eps);

    outXW = T.anchorW.x + lx;
    outYW = T.anchorW.y + ly;

    int ix = 0, iz = 0;
    rshard::ShardWorld::ixiz_stable(outXW, outYW, cell, ix, iz);
    return (ix == T.ix && iz == T.iz);
}

static void TerrainProbe_UsesShardWorldRaycast(rshard::ShardWorld& world)
{
    SECTION("TerrainProbe (ShardWorld::raycastWorld)");

    std::size_t totalTiles = 0;
    std::size_t tilesWithTerrainHit = 0;

    world.forEachTile([&](rshard::ShardWorld::TileSim& T)
        {
            ++totalTiles;

            float xW = 0.f, yW = 0.f;
            if (!PickProbePointOnThisTile(world, T, xW, yW)) return;

            rshard::RaycastWorldHit h{};
            const bool hitOk = RaycastDown_World(world, xW, yW, 0u, h);
            if (!hitOk) {
                std::printf("[TerrainProbe] tile=(%d,%d) pW=(%.2f,%.2f) NO HIT\n",
                    T.ix, T.iz, (double)xW, (double)yW);
                return;
            }

            std::printf("[TerrainProbe] tile=(%d,%d) pW=(%.2f,%.2f) hit=1 eid=%u z=%.3f frac=%.6f\n",
                T.ix, T.iz, (double)xW, (double)yW,
                (unsigned)h.eid, (double)h.pointW.z, (double)h.fraction);

            if (IsTerrainEid(h.eid)) ++tilesWithTerrainHit;
        });

    std::printf("[TerrainProbe] totalTiles=%zu tilesWithTerrainHit=%zu\n", totalTiles, tilesWithTerrainHit);

    REQUIRE(totalTiles > 0, "TerrainProbe: world has 0 tiles");
    REQUIRE(tilesWithTerrainHit > 0, "TerrainProbe: raycastWorld never hit terrain on any tile");
}

static bool GetAnyValidTerrainSample(
    rshard::ShardWorld& world,
    float& outXW, float& outYW, float& outGroundZW,
    int& outIx, int& outIz)
{
    bool found = false;

    world.forEachTile([&](rshard::ShardWorld::TileSim& T)
        {
            if (found) return;

            float xW = 0.f, yW = 0.f;
            if (!PickProbePointOnThisTile(world, T, xW, yW)) return;

            rshard::RaycastWorldHit h{};
            if (!RaycastDown_World(world, xW, yW, 0u, h)) return;
            if (!IsTerrainEid(h.eid)) return;

            outXW = xW;
            outYW = yW;
            outGroundZW = h.pointW.z;
            outIx = T.ix;
            outIz = T.iz;
            found = true;
        });

    return found;
}

static void AddCapsule_Defaults(
    rshard::ShardWorld& world,
    std::uint32_t eid,
    const RF::Transform& tW,
    float radius = 0.75f,
    float height = 1.5f,   // Bullet convention in your header: cylinder height (not half-height)
    float mass = 75.0f,
    bool kinematic = false,
    bool ccd = false)
{
    world.addCapsule(
        eid,
        tW,
        radius,
        height,
        mass,
        RF::Physics::MaterialId{},   // default material id
        kinematic,
        ccd,
        RF::Vec3{ 0,0,0 }
    );
}

static void Spawn_IgnoreRay_Remove(rshard::ShardWorld& world, float xW, float yW, float groundZW)
{
    SECTION("Spawn + IgnoreEid raycast + remove");

    const std::uint32_t eidA = 4001;

    RF::Transform t{};
    t.px = xW;
    t.py = yW;
    t.pz = groundZW + 10.0f;
    t.yaw = 0.f;

    AddCapsule_Defaults(world, eidA, t);

    // no-ignore should hit capsule first (because it’s above terrain)
    rshard::RaycastWorldHit hNoIgnore{};
    REQUIRE(RaycastDown_World(world, xW, yW, 0u, hNoIgnore, groundZW + 5000.f), "Spawn: raycastWorld(no-ignore) failed");
    REQUIRE(hNoIgnore.eid == eidA, "Spawn: expected first hit = capsule");

    // ignore capsule -> should hit terrain
    rshard::RaycastWorldHit hIgnore{};
    REQUIRE(RaycastDown_World(world, xW, yW, eidA, hIgnore, groundZW + 5000.f), "Spawn: raycastWorld(ignore) failed");
    REQUIRE(IsTerrainEid(hIgnore.eid), "Spawn: expected ignore ray to hit terrain");

    std::printf("[Spawn] eid=%u groundZ=%.3f capsuleHitZ=%.3f terrainHitZ=%.3f\n",
        eidA, (double)groundZW, (double)hNoIgnore.pointW.z, (double)hIgnore.pointW.z);

    world.removeBody(eidA);

    // after remove: should hit terrain again
    rshard::RaycastWorldHit hAfter{};
    REQUIRE(RaycastDown_World(world, xW, yW, 0u, hAfter, groundZW + 5000.f), "Spawn: raycast failed after removeBody()");
    REQUIRE(IsTerrainEid(hAfter.eid), "Spawn: expected terrain after removeBody()");

    // idempotent
    world.removeBody(eidA);
}

static void AOI_Basic(rshard::ShardWorld& world, float baseXW, float baseYW, float groundZW)
{
    SECTION("AOI basic");

    const std::uint32_t eidA = 3001, eidB = 3002, eidC = 3003;

    RF::Transform a{}; a.px = baseXW + 10.f;  a.py = baseYW + 10.f;  a.pz = groundZW + 10.f;
    RF::Transform b{}; b.px = baseXW + 30.f;  b.py = baseYW + 10.f;  b.pz = groundZW + 10.f;
    RF::Transform c{}; c.px = baseXW + 800.f; c.py = baseYW + 800.f; c.pz = groundZW + 10.f;

    AddCapsule_Defaults(world, eidA, a);
    AddCapsule_Defaults(world, eidB, b);
    AddCapsule_Defaults(world, eidC, c);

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
    SECTION("Rebucket by pose jump (no Bullet types)");

    const std::uint32_t eid = 2001;

    RF::Transform t{};
    t.px = baseXW;
    t.py = baseYW;
    t.pz = groundZW + 10.f;
    t.yaw = 0.f;

    AddCapsule_Defaults(world, eid, t);

    auto* T0 = world.debug_tileOfEid(eid);
    REQUIRE(T0 != nullptr, "Rebucket: tile null after spawn");
    REQUIRE(T0->phys != nullptr, "Rebucket: tile phys null after spawn");

    const int ix0 = T0->ix;
    const int iz0 = T0->iz;

    RiftPhys::Pose pL{};
    REQUIRE(T0->phys->get_pose(eid, pL), "Rebucket: get_pose failed");

    const float jump = world.cellMeters() + 32.0f;

    // IMPORTANT: this is LOCAL SPACE in the tile-world.
    pL.px += jump;

    T0->phys->set_pose_kinematic(eid, pL);

    const bool moved = world.maybeRebucketEntity(eid);
    REQUIRE(moved, "Rebucket: maybeRebucketEntity returned false");

    auto* T1 = world.debug_tileOfEid(eid);
    REQUIRE(T1 != nullptr, "Rebucket: tile null after rebucket");
    REQUIRE(T1 != T0, "Rebucket: still in same TileSim after rebucket");

    std::printf("[Rebucket] OK eid=%u (%d,%d)->(%d,%d)\n", eid, ix0, iz0, T1->ix, T1->iz);

    world.removeBody(eid);
}

static void CapsuleSweep_HitsOtherCapsule(rshard::ShardWorld& world, float baseXW, float baseYW, float groundZW)
{
    SECTION("CapsuleSweep hits other capsule");

    constexpr float kRadius = 0.75f;
    constexpr float kHeight = 1.5f; // cylinder height

    const std::uint32_t eidA = 5001;
    const std::uint32_t eidB = 5002;

    RF::Transform a{};
    a.px = baseXW + 50.f;
    a.py = baseYW + 50.f;
    a.pz = groundZW + 10.f;
    a.yaw = 0.f;

    RF::Transform b = a;
    b.px += 4.0f;

    AddCapsule_Defaults(world, eidA, a, kRadius, kHeight);
    AddCapsule_Defaults(world, eidB, b, kRadius, kHeight);

    rshard::CapsuleSweepWorldQuery q{};
    q.fromW = RF::Vec3{ a.px - 6.0f, a.py, a.pz };
    q.toW = RF::Vec3{ b.px + 6.0f, b.py, b.pz };
    q.radius = kRadius;
    q.height = kHeight;
    q.ignoreEid = eidA;

    rshard::CapsuleSweepWorldHit h{};
    REQUIRE(world.capsuleSweepWorld(q, h), "CapsuleSweep: capsuleSweepWorld returned false");
    REQUIRE(h.hit, "CapsuleSweep: no hit");

    REQUIREF(h.eid == eidB || IsTerrainEid(h.eid),
        "CapsuleSweep: expected hit eidB=%u or terrain, got %u", eidB, h.eid);

    std::printf("[CapsuleSweep] hit=%u eid=%u frac=%.6f overlap=%u\n",
        h.hit ? 1u : 0u, h.eid, (double)h.fraction, h.startedOverlapping ? 1u : 0u);

    world.removeBody(eidA);
    world.removeBody(eidB);
}

struct CombatMoveKnobs
{
    int   players = 128;
    int   ticks = 1200;
    float dt = 1.0f / 60.0f;

    float ringRadius = 600.0f;
    float tangentialSpeed = 6.0f;
    float radialWobbleAmp = 12.0f;
    float radialWobbleHz = 0.25f;

    float aoiRadius = 96.0f;
    int   aoiMaxOut = 64;

    bool  ensureTilesForTargetPos = true;

    bool  doAOISanityChecks = true;
    bool  verbose = false;
    int   logEveryTicks = 120;
};

static void CombatMove_RebucketStress(
    rshard::ShardWorld& world,
    float centerXW, float centerYW,
    float groundZW,
    const CombatMoveKnobs& K)
{
    SECTION("CombatMove + rebucket stress (no Bullet types)");

    constexpr float kTwoPi = 6.2831853071795864769f;

    const float ringR = K.ringRadius;
    const float cx = centerXW;
    const float cy = centerYW;

    std::printf("[CombatMove] center=(%.2f,%.2f) ringR=%.2f players=%d ticks=%d\n",
        (double)cx, (double)cy, (double)ringR, K.players, K.ticks);

    std::vector<std::uint32_t> eids;
    eids.reserve((size_t)K.players);

    std::vector<float> basePhase;
    basePhase.reserve((size_t)K.players);

    for (int i = 0; i < K.players; ++i)
    {
        const std::uint32_t eid = 700000u + (std::uint32_t)i;
        const float a0 = kTwoPi * (float(i) / float(std::max(1, K.players)));

        basePhase.push_back(a0);
        eids.push_back(eid);

        const float xW = cx + std::cos(a0) * ringR;
        const float yW = cy + std::sin(a0) * ringR;

        if (K.ensureTilesForTargetPos) (void)world.ensureTileAtWorld(xW, yW);

        RF::Transform t{};
        t.px = xW;
        t.py = yW;
        t.pz = groundZW + 10.0f;
        t.yaw = a0;

        AddCapsule_Defaults(world, eid, t);
        world.aoiMove(eid, xW, yW);
    }

    auto sanityAOI = [&](float xW, float yW, std::uint32_t eid)
        {
            if (!K.doAOISanityChecks) return;

            std::vector<std::uint32_t> out;
            world.queryAOI(xW, yW, K.aoiRadius, (std::uint32_t)K.aoiMaxOut, out);

            const bool hasSelf = (std::find(out.begin(), out.end(), eid) != out.end());
            if (hasSelf) return;

            const bool saturated = ((int)out.size() >= K.aoiMaxOut);
            if (!saturated) FAILF("CombatMove: AOI missing self eid=%u out=%zu", eid, out.size());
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

            const float omega = (ringR > 1e-3f) ? (K.tangentialSpeed / ringR) : 0.0f;
            const float a = a0 + omega * tsec;

            float r = ringR;
            if (K.radialWobbleAmp > 0.0f) {
                const float wob = std::sin(kTwoPi * K.radialWobbleHz * tsec + a0);
                r += K.radialWobbleAmp * wob;
            }

            const float xW = cx + std::cos(a) * r;
            const float yW = cy + std::sin(a) * r;
            const float zW = groundZW + 10.0f;

            if (K.ensureTilesForTargetPos) (void)world.ensureTileAtWorld(xW, yW);

            auto* TT = world.debug_tileOfEid(eid);
            REQUIRE(TT != nullptr, "CombatMove: tileOfEid null");
            REQUIRE(TT->phys != nullptr, "CombatMove: tile phys null");

            RiftPhys::Pose pL{};
            pL.px = xW - TT->anchorW.x;
            pL.py = yW - TT->anchorW.y;
            pL.pz = zW - TT->anchorW.z;
            pL.yaw = 0.0f;

            TT->phys->set_pose_kinematic(eid, pL);

            world.aoiMove(eid, xW, yW);

            const bool moved = world.maybeRebucketEntity(eid);
            if (moved) ++rebucketCount;

            sanityAOI(xW, yW, eid);

            if (K.verbose) {
                auto* T2 = world.debug_tileOfEid(eid);
                std::printf("[Tick %d] eid=%u posW=(%.2f,%.2f,%.2f) tile=(%d,%d)\n",
                    tick, eid, (double)xW, (double)yW, (double)zW,
                    T2 ? T2->ix : 9999, T2 ? T2->iz : 9999);
            }
        }

        if ((tick % std::max(1, K.logEveryTicks)) == 0) {
            std::size_t totalDyn = 0;
            world.forEachTile([&](rshard::ShardWorld::TileSim& T)
                {
                    totalDyn += T.dynEntities.size();
                });

            std::printf("[CombatMove] tick=%d/%d players=%d totalDyn=%zu rebuckets=%d\n",
                tick, K.ticks, K.players, totalDyn, rebucketCount);
        }
    }

    // Each eid should be in exactly one tile dynEntities set.
    for (int i = 0; i < K.players; ++i)
    {
        const std::uint32_t eid = eids[(size_t)i];
        std::size_t tilesContaining = 0;

        world.forEachTile([&](rshard::ShardWorld::TileSim& T)
            {
                if (T.dynEntities.find(eid) != T.dynEntities.end())
                    ++tilesContaining;
            });

        REQUIREF(tilesContaining == 1, "CombatMove: eid %u present in %zu tiles (dup/leak)", eid, tilesContaining);
    }

    for (auto eid : eids) world.removeBody(eid);

    std::printf("[CombatMove] OK ticks=%d players=%d rebuckets=%d\n", K.ticks, K.players, rebucketCount);
}

int main()
{
#ifdef _MSC_VER
    _putenv_s("RIFT_TERRAIN_ROOT", ".\\data\\terrains");
#endif
    _putenv_s("RIFT_TERRAIN_MPS", "1.0");
    _putenv_s("RIFT_TERRAIN_RES", "4097");

    using namespace rshard;

    WorldConfig cfg{};
    cfg.cellMeters = 1024.0f;
    cfg.haloMeters = 16.0f;

    ShardWorld world{};
    world.init(cfg);

    SECTION("Terrain build");
    TerrainRawExistsForTerrainTile(0, 0);
    const int tiles = world.buildTerrainFromEnv();
    REQUIREF(tiles > 0, "buildTerrainFromEnv loaded 0 tiles (tiles=%d)", tiles);

    TerrainProbe_UsesShardWorldRaycast(world);

    float xW = 0.f, yW = 0.f, groundZW = 0.f;
    int ix = 0, iz = 0;
    REQUIRE(GetAnyValidTerrainSample(world, xW, yW, groundZW, ix, iz),
        "No valid terrain sample found (raycast never hit terrain)");

    std::printf("[Sample] tile=(%d,%d) pW=(%.2f,%.2f) groundZ=%.3f\n",
        ix, iz, (double)xW, (double)yW, (double)groundZW);

    Spawn_IgnoreRay_Remove(world, xW, yW, groundZW);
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

    if (K.ensureTilesForTargetPos)
    {
        const int tileSpan = env_i("RIFT_TERRAIN_TILESPAN", 4096);

        int tx0 = 0, ty0 = 0;
        TerrainTileFromWorld(xW, yW, tileSpan, tx0, ty0);

        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int tx = tx0 + dx;
                const int ty = ty0 + dy;

                if (!TerrainRawExistsForTerrainTile(tx, ty)) {
                    std::printf("[Warn] Missing terrain raw for terrainTile (%d,%d): hm_%d_%d.raw\n",
                        tx, ty, tx, ty);
                }
            }
        }
    }

    CombatMove_RebucketStress(world, xW, yW, groundZW, K);

    std::printf("\nALL TESTS PASSED\n");
    return 0;
}
