// File: RiftShard/src/RiftShard/internal/ShardWorld.cpp

#include "pch.h"
#include "../../../include/RiftShard/ShardWorld.hpp"
#include "../../../include/RiftShard/Config.hpp"

#include "include/RiftShared/DetMath.hpp"
#include "include/RiftShared/Physics/RiftMaterials.hpp"
#include "include/RiftShared/Physics/PhysicsBridge.hpp"
#include "include/RiftShared/Physics/PhysicsWorld.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
    inline RF::Quaternion YawQuat(float yaw) noexcept {
        const float h = 0.5f * yaw;
        return RF::Quaternion{ 0.0f, std::sin(h), 0.0f, std::cos(h) };
    }
}
namespace {
    template <class W>
    concept HasSetHFEnabled = requires(W & w) {
        { w.SetHeightfieldEnabled(true) } -> std::same_as<RPhysResult>;
    };

    template <class W>
    concept HasEnableHF = requires(W & w) {
        { w.EnableHeightfield(true) } -> std::same_as<RPhysResult>;
    };

    template <class W>
    static RPhysResult EnableHeightfieldIfSupported(W& w)
    {
        if constexpr (HasSetHFEnabled<W>) {
            return w.SetHeightfieldEnabled(true);
        }
        else if constexpr (HasEnableHF<W>) {
            return w.EnableHeightfield(true);
        }
        else {
            std::cerr << "[ShardWorld] WARNING: No heightfield enable API exposed by wrapper. HF likely disabled.\n";
            return (RPhysResult)0xDEAD;
        }

    }
}

namespace Phys = RF::Physics;
using RF::Physics::MaterialId;

// ---- capsule tuning ----

static constexpr float kCapsuleRadius = 0.75f;
static constexpr float kCapsuleCylH = 1.50f;
static constexpr float kSpawnSkin = 0.10f;

static inline float CapsuleHalfHeight() noexcept { return 0.5f * kCapsuleCylH; }

static inline float CapsuleCenterOff() noexcept {
    return CapsuleHalfHeight() + kCapsuleRadius + kSpawnSkin;
}

static inline RF::Vec3 DefaultCenterOffsetLocal() noexcept {
    return RF::Vec3{ 0.0f, 0.0f, CapsuleCenterOff() };
}

// ---- helpers ----

static bool RaycastGroundZLocal(
    const RiftPhysRust::World& w,
    float xL, float yL,
    std::uint32_t ignoreBody,
    float& outZ);

static bool SnapCapsuleToGround(rshard::ShardWorld::TileSim& T, std::uint32_t eid, bool zeroVelocity);

namespace rshard {

    ShardWorld::TileSim::TileSim(int ix_, int iz_, float cellMeters)
        : ix(ix_)
        , iz(iz_)
        , anchorX((ix_ + 0.5f)* cellMeters)
        , anchorY((iz_ + 0.5f)* cellMeters)
        , anchorZ(0.0f)
    {
    }

    void ShardWorld::init(const WorldConfig& cfg) {
        grid_.Cell = cfg.cellMeters;
        grid_.Halo = cfg.haloMeters;
    }

    static inline std::int64_t GridKey(int ix, int iz) {
        return (static_cast<std::int64_t>(ix) << 32) ^ static_cast<std::uint32_t>(iz);
    }

    TerrainTileKey ShardWorld::terrainKeyForWorld(float wx, float wy) const
    {
        if (!terrainReady_ || terrainSpanMeters_ <= 0.0f) return TerrainTileKey{ 0,0 };

        constexpr float kEps = 1e-4f;
        const float x = (wx > 0.f) ? (wx - kEps) : (wx + kEps);
        const float y = (wy > 0.f) ? (wy - kEps) : (wy + kEps);

        const int tx = static_cast<int>(std::floor(x / terrainSpanMeters_));
        const int ty = static_cast<int>(std::floor(y / terrainSpanMeters_));
        return TerrainTileKey{ tx, ty };
    }

    bool ShardWorld::ensureTerrainAt(TileSim& T, float wx, float wy)
    {
        if (!terrainReady_) return false;
        const TerrainTileKey k = terrainKeyForWorld(wx, wy);
        return installTerrainForTile(T, k);
    }

    void ShardWorld::initTileWorld(TileSim& T)
    {
        auto created = RiftPhysRust::World::Create(1024u, 4096u);
        if (created.result != RPHYS_OK || !created.world)
        {
            std::cerr << "[ShardWorld] tile world create failed (" << T.ix << "," << T.iz
                << ") result=" << (int)created.result
                << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                << "\n";
            return;
        }

        T.world = std::move(created.world);

        const std::uint64_t key =
            (static_cast<std::uint64_t>(static_cast<std::int32_t>(T.ix)) << 32)
            ^ static_cast<std::uint32_t>(static_cast<std::int32_t>(T.iz));

        if (T.world->SetEpoch(key) != RPHYS_OK) {
            std::cerr << "[ShardWorld] SetEpoch failed (" << T.ix << "," << T.iz << ")\n";
        }
        if (T.world->SetRngSeed(key ^ 0x9E3779B97F4A7C15ull) != RPHYS_OK) {
            std::cerr << "[ShardWorld] SetRngSeed failed (" << T.ix << "," << T.iz << ")\n";
        }
        if (T.world->Step(0.0f) != RPHYS_OK) {
            std::cerr << "[ShardWorld] Initial Step(0) failed (" << T.ix << "," << T.iz << ")\n";
        }
    }

    bool ShardWorld::installTerrainForTile(TileSim& T, const TerrainTileKey& k)
    {
        if (!T.world) return false;

        if (T.terrainInstalled && T.terrainKey.x == k.x && T.terrainKey.y == k.y && T.hfValid)
            return true;

        T.hfValid = false;

        const TerrainTile& tile = terrain_.GetOrBuild(k);
        if (tile.heights.empty() || tile.W <= 1 || tile.H <= 1)
            return false;

        if (tile.W != tile.H) {
            std::cerr << "[ShardWorld] heightfield must be square (W=" << tile.W << ",H=" << tile.H << ")\n";
            return false;
        }

        const std::uint32_t bytes_len = static_cast<std::uint32_t>(tile.heights.size() * sizeof(float));
        const float sizeX = float(tile.W - 1) * tile.metersPerSample;
        const float sizeY = float(tile.H - 1) * tile.metersPerSample;

        // tile.originX/Y is the MIN corner in world space (your TerrainService convention).
        // RiftPhys expects the origin to be the CENTER of the HF in local space.
        const float centerWX = tile.originX + 0.5f * sizeX;
        const float centerWY = tile.originY + 0.5f * sizeY;

        const float centerLX = centerWX - T.anchorX;
        const float centerLY = centerWY - T.anchorY;

        const float minLX = centerLX - 0.5f * sizeX;
        const float minLY = centerLY - 0.5f * sizeY;
        const float maxLX = centerLX + 0.5f * sizeX;
        const float maxLY = centerLY + 0.5f * sizeY;

        const auto* bytes = reinterpret_cast<const std::uint8_t*>(tile.heights.data());

        std::cout << "[ShardWorld] HF tile=(" << k.x << "," << k.y << ") "
            << "centerL=(" << centerLX << "," << centerLY << ") "
            << "size=(" << sizeX << "," << sizeY << ") "
            << "boundsL=[(" << minLX << "," << minLY << ")..(" << maxLX << "," << maxLY << ")] "
            << "mps=" << tile.metersPerSample
            << " W/H=" << tile.W << "\n";

        const RPhysResult r = T.world->SetHeightfieldRaw32Square(
            bytes, bytes_len,
            sizeX, sizeY,
            centerLX, centerLY,
            0.0f
        );

        if (r != RPHYS_OK) {
            std::cerr << "[ShardWorld] SetHeightfieldRaw32Square failed (tile=" << k.x << "," << k.y
                << ") result=" << (int)r
                << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                << "\n";
            return false;
        }
        const RPhysResult rEn = EnableHeightfieldIfSupported(*T.world);
        if (rEn != RPHYS_OK) {
            std::cerr << "[ShardWorld] EnableHeightfield failed (tile=" << k.x << "," << k.y
                << ") result=" << (int)rEn
                << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                << "\n";
            return false;
        }

        (void)T.world->Step(0.0f);

        // Store CENTER origin (see header comment)
        T.hfOriginX = centerLX;
        T.hfOriginY = centerLY;
        T.hfSizeX = sizeX;
        T.hfSizeY = sizeY;
        T.hfValid = true;

        T.terrainInstalled = true;
        T.terrainKey = k;
        return true;
    }

    ShardWorld::TileSim& ShardWorld::ensureTile(int ix, int iz)
    {
        const std::int64_t k = GridKey(ix, iz);
        auto it = grid_.tiles.find(k);
        if (it != grid_.tiles.end()) return *it->second;

        auto ts = std::make_unique<TileSim>(ix, iz, grid_.Cell);
        initTileWorld(*ts);

        if (terrainReady_) {
            (void)ensureTerrainAt(*ts, ts->anchorX, ts->anchorY);
        }

        auto [ins, _] = grid_.tiles.emplace(k, std::move(ts));
        return *ins->second;
    }

    ShardWorld::TileSim& ShardWorld::ensureTileAtWorld(float wx, float wy)
    {
        int ix = 0, iz = 0;
        ixiz_stable(wx, wy, grid_.Cell, ix, iz);

        TileSim& T = ensureTile(ix, iz);
        (void)ensureTerrainAt(T, wx, wy);
        return T;
    }

    int ShardWorld::buildTerrainFromEnv()
    {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
        const char* rootEnv = std::getenv("RIFT_TERRAIN_ROOT");
        const char* resEnv = std::getenv("RIFT_TERRAIN_RES");
        const char* mpsEnv = std::getenv("RIFT_TERRAIN_MPS");
        const char* patEnv = std::getenv("RIFT_TERRAIN_PATTERN");
        const char* rngEnv = std::getenv("RIFT_TERRAIN_HEIGHTRNG");
        const char* hofEnv = std::getenv("RIFT_TERRAIN_HOFF");
        const char* prfEnv = std::getenv("RIFT_TERRAIN_PREFERRAW");
#ifdef _MSC_VER
#pragma warning(pop)
#endif

        std::string root = rootEnv ? rootEnv : "Terrains";
        int         res = resEnv ? std::max(2, std::atoi(resEnv)) : 4096;
        float       mps = mpsEnv ? static_cast<float>(std::atof(mpsEnv)) : 1.0f;
        std::string pattern = patEnv ? patEnv : "hm_{x}_{y}";
        float       hrng = rngEnv ? static_cast<float>(std::atof(rngEnv)) : 300.0f;
        float       hoff = hofEnv ? static_cast<float>(std::atof(hofEnv)) : 0.0f;
        bool        prefRaw = prfEnv ? (std::atoi(prfEnv) != 0) : true;

        terrain_.Init(root,
            mps,
            res,
            pattern + ".png",
            "hm_{x}_{y}.raw",
            prefRaw,
            hrng,
            hoff,
            1337ull);

        terrainSpanMeters_ = float(res - 1) * mps;
        terrainReady_ = (terrainSpanMeters_ > 0.0f);

        auto keys = terrain_.ScanTiles(pattern);
        if (keys.empty()) keys.push_back({ 0,0 });

        int discovered = 0;
        int simTilesWithHF = 0;

        for (const auto& k : keys) {
            const TerrainTile& tile = terrain_.GetOrBuild(k);
            if (tile.heights.empty()) continue;
            ++discovered;

            const float sizeX = float(tile.W - 1) * tile.metersPerSample;
            const float sizeY = float(tile.H - 1) * tile.metersPerSample;

            const float sampleW_X = tile.originX + 0.5f * sizeX;
            const float sampleW_Y = tile.originY + 0.5f * sizeY;

            int ix = 0, iz = 0;
            ixiz_stable(sampleW_X, sampleW_Y, grid_.Cell, ix, iz);
            const std::int64_t simKey = GridKey(ix, iz);
            const bool existed = (grid_.tiles.find(simKey) != grid_.tiles.end());

            TileSim& T = ensureTileAtWorld(sampleW_X, sampleW_Y);
            if (!existed && T.hfValid) ++simTilesWithHF;
        }

        if (discovered == 0) {
            TileSim& T0 = ensureTileAtWorld(0.5f * grid_.Cell, 0.5f * grid_.Cell);
            if (T0.hfValid) simTilesWithHF = 1;
            discovered = 1;
        }

        std::cout << "[ShardWorld] terrain tiles discovered=" << discovered << "\n";
        std::cout << "[ShardWorld] loaded tiles=" << simTilesWithHF << " (per-tile RiftPhys heightfields)\n";
        return discovered;
    }

    void ShardWorld::aoiOnSpawn(std::uint32_t eid, float px, float py) { aoi_.on_spawn(eid, px, py); }
    void ShardWorld::aoiOnDespawn(std::uint32_t eid) { aoi_.on_despawn(eid); }
    void ShardWorld::aoiMove(std::uint32_t eid, float px, float py) { aoi_.move(eid, px, py); }

    void ShardWorld::queryAOI(float cx, float cy, float radius,
        std::uint32_t maxOut,
        std::vector<std::uint32_t>& out) const
    {
        aoi_.query_circle(cx, cy, radius, maxOut, out);
    }

    void ShardWorld::forEachTile(const std::function<void(TileSim&)>& fn) const {
        for (auto& kv : grid_.tiles) fn(*kv.second);
    }

    std::uint32_t ShardWorld::bodyIdForEid(std::uint32_t eid) const
    {
        auto itTile = grid_.where.find(eid);
        if (itTile == grid_.where.end()) return 0u;

        auto it = grid_.tiles.find(itTile->second);
        if (it == grid_.tiles.end() || !it->second) return 0u;

        const TileSim& T = *it->second;
        auto itB = T.bodies.find(eid);
        if (itB == T.bodies.end()) return 0u;
        return itB->second;
    }

    bool ShardWorld::tryBodyIdForEid(std::uint32_t eid, std::uint32_t& outBodyId) const
    {
        auto itTile = grid_.where.find(eid);
        if (itTile == grid_.where.end()) return false;

        auto it = grid_.tiles.find(itTile->second);
        if (it == grid_.tiles.end() || !it->second) return false;

        const TileSim& T = *it->second;
        auto itB = T.bodies.find(eid);
        if (itB == T.bodies.end()) return false;

        outBodyId = itB->second;
        return true;
    }

    RiftPhysRust::World* ShardWorld::worldForEid(std::uint32_t eid)
    {
        TileSim* T = tileOfEid(eid);
        return (T && T->world) ? T->world.get() : nullptr;
    }

    ShardWorld::TileSim* ShardWorld::tileOfEid(std::uint32_t eid)
    {
        auto it = grid_.where.find(eid);
        if (it == grid_.where.end()) return nullptr;
        auto jt = grid_.tiles.find(it->second);
        return (jt == grid_.tiles.end()) ? nullptr : jt->second.get();
    }

    void ShardWorld::addCapsule(std::uint32_t eid, const RF::Transform& t)
    {
        TileSim& T = ensureTileAtWorld(t.px, t.py);
        if (!T.world) {
            std::cerr << "[ShardWorld] addCapsule: tile world null (" << T.ix << "," << T.iz << ")\n";
            return;
        }

        const RF::Vec3 pivotPosL{
            t.px - T.anchorX,
            t.py - T.anchorY,
            t.pz - T.anchorZ
        };

        const RF::Quaternion rot = YawQuat(t.yaw);
        const RF::Vec3 offsL = DefaultCenterOffsetLocal();

        Phys::PhysicsSpawnDesc spawn{};
        spawn.position = pivotPosL;
        spawn.rotation = rot;
        spawn.centerOffsetLocal = offsL;

        std::uint32_t bodyId = RPHYS_INVALID_BODY_ID;
        const RPhysResult rAdd = Phys::AddCapsuleBody(
            *T.world,
            spawn,
            kCapsuleRadius,
            CapsuleHalfHeight(),
            1.0f,
            MaterialId::Player,
            true,
            eid,
            bodyId
        );

        const bool badId =
            (rAdd != RPHYS_OK) ||
            (bodyId == 0u) ||
            (bodyId == RPHYS_TERRAIN_BODY_ID) ||
            (bodyId == RPHYS_INVALID_BODY_ID);

        if (badId) {
            std::cerr << "[ShardWorld] AddCapsule failed (eid=" << eid
                << ", tile=" << T.ix << "," << T.iz
                << ") result=" << (int)rAdd
                << " bodyId=" << bodyId
                << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                << "\n";
            return;
        }

        T.bodies[eid] = bodyId;
        T.body2eid[bodyId] = eid;
        T.entities.insert(eid);
        T.centerOffsetLocal[eid] = offsL;

        (void)SnapCapsuleToGround(T, eid, true);

        aoiOnSpawn(eid, t.px, t.py);
        grid_.where[eid] = GridKey(T.ix, T.iz);
    }

    void ShardWorld::removeBody(std::uint32_t eid)
    {
        TileSim* T = tileOfEid(eid);
        if (T && T->world) {
            auto it = T->bodies.find(eid);
            if (it != T->bodies.end()) {
                const std::uint32_t bodyId = it->second;

                if (bodyId != 0u && bodyId != RPHYS_TERRAIN_BODY_ID) {
                    const RPhysResult rr = T->world->RemoveBody(bodyId);
                    if (rr != RPHYS_OK) {
                        std::cerr << "[ShardWorld] RemoveBody failed (eid=" << eid
                            << ", bodyId=" << bodyId
                            << ") rr=" << (unsigned)rr
                            << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                            << "\n";
                    }
                }

                T->body2eid.erase(bodyId);
                T->bodies.erase(it);
                T->entities.erase(eid);
                T->centerOffsetLocal.erase(eid);
            }
        }

        grid_.where.erase(eid);
        aoiOnDespawn(eid);
    }

    bool ShardWorld::maybeRebucketEntity(std::uint32_t eid)
    {
        TileSim* Tsrc = tileOfEid(eid);
        if (!Tsrc || !Tsrc->world) return false;

        auto itB = Tsrc->bodies.find(eid);
        if (itB == Tsrc->bodies.end()) return false;

        const std::uint32_t bodyIdSrc = itB->second;

        Phys::Pose comPose{};
        {
            RPhysIsometry iso{};
            if (Tsrc->world->GetPose(bodyIdSrc, iso) != RPHYS_OK) return false;
            comPose = Phys::FromRPhysIso(iso);
        }

        const float safe = grid_.Cell * 0.5f - grid_.Halo;
        const bool outX = (comPose.position.x < -safe) || (comPose.position.x > safe);
        const bool outY = (comPose.position.y < -safe) || (comPose.position.y > safe);
        if (!outX && !outY) return false;

        RF::Vec3 offsL = DefaultCenterOffsetLocal();
        if (auto itOff = Tsrc->centerOffsetLocal.find(eid); itOff != Tsrc->centerOffsetLocal.end()) {
            offsL = itOff->second;
        }

        const Phys::Pose pivotPoseSrcL = Phys::ComToPivot(comPose, offsL);

        const RF::Vec3 pivotWorld{
            pivotPoseSrcL.position.x + Tsrc->anchorX,
            pivotPoseSrcL.position.y + Tsrc->anchorY,
            pivotPoseSrcL.position.z + Tsrc->anchorZ
        };

        int ixNew = 0, izNew = 0;
        ixiz_stable(pivotWorld.x, pivotWorld.y, grid_.Cell, ixNew, izNew);
        if (ixNew == Tsrc->ix && izNew == Tsrc->iz) return false;

        TileSim& Tdst = ensureTile(ixNew, izNew);
        if (!Tdst.world) return false;

        (void)ensureTerrainAt(Tdst, pivotWorld.x, pivotWorld.y);

        RPhysVelocity rv{};
        (void)Tsrc->world->GetVelocity(bodyIdSrc, rv);
        const Phys::Velocity vel = Phys::FromRPhysVelocity(rv);

        const RF::Vec3 pivotDstL{
            pivotWorld.x - Tdst.anchorX,
            pivotWorld.y - Tdst.anchorY,
            pivotWorld.z - Tdst.anchorZ
        };

        Phys::PhysicsSpawnDesc spawn{};
        spawn.position = pivotDstL;
        spawn.rotation = pivotPoseSrcL.rotation;
        spawn.centerOffsetLocal = offsL;

        std::uint32_t bodyIdDst = RPHYS_INVALID_BODY_ID;
        const RPhysResult rAdd = Phys::AddCapsuleBody(
            *Tdst.world,
            spawn,
            kCapsuleRadius,
            CapsuleHalfHeight(),
            1.0f,
            MaterialId::Player,
            true,
            eid,
            bodyIdDst
        );

        const bool badId =
            (rAdd != RPHYS_OK) ||
            (bodyIdDst == 0u) ||
            (bodyIdDst == RPHYS_TERRAIN_BODY_ID) ||
            (bodyIdDst == RPHYS_INVALID_BODY_ID);

        if (badId) {
            std::cerr << "[ShardWorld] rebucket AddCapsule failed (eid=" << eid
                << ", dst=" << ixNew << "," << izNew
                << ") result=" << (int)rAdd
                << " bodyIdDst=" << bodyIdDst
                << " err=" << (RiftPhysRust::World::LastErrorMessage() ? RiftPhysRust::World::LastErrorMessage() : "")
                << "\n";
            return false;
        }

        (void)Phys::SetVelocity(*Tdst.world, bodyIdDst, vel);

        if (bodyIdSrc != 0u && bodyIdSrc != RPHYS_TERRAIN_BODY_ID) {
            (void)Tsrc->world->RemoveBody(bodyIdSrc);
        }

        Tsrc->body2eid.erase(bodyIdSrc);
        Tsrc->bodies.erase(itB);
        Tsrc->entities.erase(eid);
        Tsrc->centerOffsetLocal.erase(eid);

        Tdst.bodies[eid] = bodyIdDst;
        Tdst.body2eid[bodyIdDst] = eid;
        Tdst.entities.insert(eid);
        Tdst.centerOffsetLocal[eid] = offsL;

        grid_.where[eid] = GridKey(ixNew, izNew);

        (void)SnapCapsuleToGround(Tdst, eid, false);
        return true;
    }

    bool ShardWorld::capsuleSweepWorld(const CapsuleSweepWorldQuery& q, CapsuleSweepWorldHit& outHit)
    {
        outHit = CapsuleSweepWorldHit{};

        const RF::Vec3 origFromW = q.fromW;
        const RF::Vec3 origToW = q.toW;

        RF::Vec3 fromW = origFromW;
        RF::Vec3 toW = origToW;

        const RF::Vec3 seg = VSub(toW, fromW);
        const float    segLen = VLen(seg);

        float nudgeDist = 0.0f;
        bool  nudged = false;

        if (q.ignoreEid != 0 && segLen > 1e-6f) {
            RF::Vec3 dir = VMul(seg, 1.0f / segLen);
            if (!RF::Det::NormalizeDir(dir)) dir = RF::Vec3{ 0.f, 0.f, 0.f };

            nudgeDist = (2.0f * q.radius) + RF::Det::kNudgeEps;

            if (nudgeDist < (segLen - 1e-4f) && (dir.x != 0.f || dir.y != 0.f || dir.z != 0.f)) {
                fromW = VAdd(fromW, VMul(dir, nudgeDist));
                nudged = true;
            }
        }

        const RF::Vec3 p0 = fromW;
        const RF::Vec3 p1 = toW;

        RF::Vec3 pts[5] = {
            p0,
            { p0.x + (p1.x - p0.x) * 0.25f, p0.y + (p1.y - p0.y) * 0.25f, p0.z + (p1.z - p0.z) * 0.25f },
            { p0.x + (p1.x - p0.x) * 0.50f, p0.y + (p1.y - p0.y) * 0.50f, p0.z + (p1.z - p0.z) * 0.50f },
            { p0.x + (p1.x - p0.x) * 0.75f, p0.y + (p1.y - p0.y) * 0.75f, p0.z + (p1.z - p0.z) * 0.75f },
            p1
        };

        std::vector<TileSim*> tiles;
        tiles.reserve(8);

        auto already = [&](TileSim* t) {
            return std::find(tiles.begin(), tiles.end(), t) != tiles.end();
            };

        for (const auto& pw : pts) {
            TileSim& T = ensureTileAtWorld(pw.x, pw.y);
            if (!already(&T)) tiles.push_back(&T);
        }

        float bestFrac = 1.0f;
        bool  anyHit = false;
        Phys::CapsuleSweepHit best{};
        TileSim* bestTile = nullptr;

        for (TileSim* T : tiles) {
            if (!T || !T->world) continue;

            const RF::Vec3 fromL{ fromW.x - T->anchorX, fromW.y - T->anchorY, fromW.z - T->anchorZ };
            const RF::Vec3 toL{ toW.x - T->anchorX, toW.y - T->anchorY, toW.z - T->anchorZ };

            std::uint32_t ignoreBody = RPHYS_INVALID_BODY_ID;
            if (q.ignoreEid != 0) {
                auto it = T->bodies.find(q.ignoreEid);
                ignoreBody = (it != T->bodies.end()) ? it->second : RPHYS_INVALID_BODY_ID;
            }

            Phys::CapsuleSweepHit h{};
            const RPhysResult rr = Phys::CapsuleSweepClosest(
                *T->world,
                fromL, toL,
                q.radius, q.halfHeight,
                h,
                ignoreBody
            );
            if (rr != RPHYS_OK) continue;
            if (!h.hit) continue;

            if (h.fraction < bestFrac) {
                bestFrac = h.fraction;
                best = h;
                bestTile = T;
                anyHit = true;
            }
        }

        if (!anyHit || !bestTile) return true;

        outHit.hit = true;
        outHit.startedOverlapping = best.startedOverlapping;
        outHit.fraction = best.fraction;

        if (best.body == RPHYS_TERRAIN_BODY_ID) {
            outHit.eid = 0;
        }
        else {
            const auto itE = bestTile->body2eid.find(best.body);
            if (itE == bestTile->body2eid.end()) return false;
            outHit.eid = itE->second;
        }

        if (nudged) {
            const float origLen = VLen(VSub(origToW, origFromW));
            const float newLen = VLen(VSub(toW, fromW));
            if (origLen > 1e-6f && newLen > 1e-6f) {
                const float d = nudgeDist + best.fraction * newLen;
                float f = d / origLen;
                if (f < 0.f) f = 0.f;
                if (f > 1.f) f = 1.f;
                outHit.fraction = f;
            }
        }

        outHit.pointW = RF::Vec3{
            best.point.x + bestTile->anchorX,
            best.point.y + bestTile->anchorY,
            best.point.z + bestTile->anchorZ
        };

        outHit.normalW = best.normal;
        return true;
    }

    bool ShardWorld::raycastWorld(const RaycastWorldQuery& q, RaycastWorldHit& outHit)
    {
        outHit = RaycastWorldHit{};

        RF::Vec3 dir = q.dirUnitW;
        if (!RF::Det::NormalizeDir(dir)) return false;

        RF::Vec3 originW = q.originW;
        if (q.ignoreEid != 0) {
            originW.x += dir.x * RF::Det::kNudgeEps;
            originW.y += dir.y * RF::Det::kNudgeEps;
            originW.z += dir.z * RF::Det::kNudgeEps;
        }

        const RF::Vec3 endW{
            originW.x + dir.x * q.maxDist,
            originW.y + dir.y * q.maxDist,
            originW.z + dir.z * q.maxDist
        };

        RF::Vec3 pts[5] = {
            originW,
            { originW.x + (endW.x - originW.x) * 0.25f, originW.y + (endW.y - originW.y) * 0.25f, originW.z + (endW.z - originW.z) * 0.25f },
            { originW.x + (endW.x - originW.x) * 0.50f, originW.y + (endW.y - originW.y) * 0.50f, originW.z + (endW.z - originW.z) * 0.50f },
            { originW.x + (endW.x - originW.x) * 0.75f, originW.y + (endW.y - originW.y) * 0.75f, originW.z + (endW.z - originW.z) * 0.75f },
            endW
        };

        std::vector<TileSim*> tiles;
        tiles.reserve(8);

        auto already = [&](TileSim* t) {
            return std::find(tiles.begin(), tiles.end(), t) != tiles.end();
            };

        for (const auto& pw : pts) {
            TileSim& T = ensureTileAtWorld(pw.x, pw.y);
            if (!already(&T)) tiles.push_back(&T);
        }

        float bestFrac = 1.0f;
        bool  anyHit = false;
        Phys::RaycastHit best{};
        TileSim* bestTile = nullptr;

        for (TileSim* T : tiles) {
            if (!T || !T->world) continue;

            std::uint32_t ignoreBody = RPHYS_INVALID_BODY_ID;
            if (q.ignoreEid != 0) {
                auto it = T->bodies.find(q.ignoreEid);
                ignoreBody = (it != T->bodies.end()) ? it->second : RPHYS_INVALID_BODY_ID;
            }

            const RF::Vec3 originL{
                originW.x - T->anchorX,
                originW.y - T->anchorY,
                originW.z - T->anchorZ
            };

            Phys::RaycastHit hit{};
            const RPhysResult rr = Phys::RaycastClosest(
                *T->world,
                originL,
                dir,
                q.maxDist,
                hit,
                ignoreBody
            );
            if (rr != RPHYS_OK) {
                const char* err = RiftPhysRust::World::LastErrorMessage();
                std::printf("[RaycastWorld] rr=%u tile=(%d,%d) ignoreBody=%u originL=(%.3f,%.3f,%.3f) dir=(%.3f,%.3f,%.3f) err=%s\n",
                    (unsigned)rr, T->ix, T->iz, (unsigned)ignoreBody,
                    (double)originL.x, (double)originL.y, (double)originL.z,
                    (double)dir.x, (double)dir.y, (double)dir.z,
                    (err && err[0]) ? err : "<none>"
                );
                return false;
            }

            if (!hit.hit) continue;

            if (hit.fraction < bestFrac) {
                bestFrac = hit.fraction;
                best = hit;
                bestTile = T;
                anyHit = true;
            }
        }

        if (!anyHit || !bestTile) return true;

        outHit.hit = true;
        outHit.fraction = best.fraction;

        if (best.body == RPHYS_TERRAIN_BODY_ID) {
            outHit.eid = 0;
        }
        else {
            const auto itE = bestTile->body2eid.find(best.body);
            if (itE == bestTile->body2eid.end()) return false;
            outHit.eid = itE->second;
        }

        outHit.pointW = RF::Vec3{
            best.point.x + bestTile->anchorX,
            best.point.y + bestTile->anchorY,
            best.point.z + bestTile->anchorZ
        };

        outHit.normalW = best.normal;
        return true;
    }

} // namespace rshard

// ---- helpers ----

static bool RaycastGroundZLocal(
    const RiftPhysRust::World& w,
    float xL, float yL,
    std::uint32_t ignoreBody,
    float& outZ)
{
    Phys::RaycastHit hit{};
    const RF::Vec3 origin{ xL, yL, 50000.0f };
    const RF::Vec3 dir{ 0.0f, 0.0f, -1.0f };

    const RPhysResult rr = Phys::RaycastClosest(
        w,
        origin,
        dir,
        100000.0f,
        hit,
        ignoreBody
    );
    if (rr != RPHYS_OK) return false;
    if (!hit.hit) return false;
    if (hit.body != RPHYS_TERRAIN_BODY_ID) return false;

    outZ = hit.point.z;
    return true;
}

static bool SnapCapsuleToGround(rshard::ShardWorld::TileSim& T, std::uint32_t eid, bool zeroVelocity)
{
    auto itB = T.bodies.find(eid);
    if (itB == T.bodies.end()) return false;
    if (!T.world) return false;

    const std::uint32_t bodyId = itB->second;

    RF::Vec3 offsL = DefaultCenterOffsetLocal();
    if (auto itOff = T.centerOffsetLocal.find(eid); itOff != T.centerOffsetLocal.end()) {
        offsL = itOff->second;
    }

    Phys::Pose pivotPose{};
    if (Phys::GetPosePivot(*T.world, bodyId, offsL, pivotPose) != RPHYS_OK) return false;

    float groundZ = 0.f;
    if (!RaycastGroundZLocal(*T.world, pivotPose.position.x, pivotPose.position.y, bodyId, groundZ)) return false;

    pivotPose.position.z = groundZ;

    if (Phys::SetPosePivot(*T.world, bodyId, offsL, pivotPose) != RPHYS_OK) return false;

    if (!zeroVelocity) return true;

    Phys::Velocity v{};
    v.linear = RF::Vec3{ 0.f, 0.f, 0.f };
    v.angular = RF::Vec3{ 0.f, 0.f, 0.f };
    return (Phys::SetVelocity(*T.world, bodyId, v) == RPHYS_OK);
}
