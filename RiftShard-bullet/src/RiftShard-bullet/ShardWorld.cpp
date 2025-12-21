// File: RiftShard-bullet/src/ShardWorld.cpp
#define _CRT_SECURE_NO_WARNINGS

#include "include/RiftShard-bullet/ShardWorld.hpp"

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp" // for MakeBulletPhysics()
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"

#include <cmath>
#include <algorithm>

namespace rshard {

    // -----------------------------
    // Tile plumbing
    // -----------------------------

    ShardWorld::TileSim& ShardWorld::ensureTile(int ix, int iz) {
        const std::int64_t k = SimGrid::key(ix, iz);
        auto it = grid_.tiles.find(k);
        if (it != grid_.tiles.end())
            return *it->second;

        auto T = std::make_unique<TileSim>();
        T->ix = ix;
        T->iz = iz;

        // Anchor at tile origin in world space (Z=0; terrain provides heights)
        T->anchorW = RF::Vec3{ ix * grid_.Cell, iz * grid_.Cell, 0.0f };

        initTileWorld(*T);

        auto* out = T.get();
        grid_.tiles.emplace(k, std::move(T));
        return *out;
    }

    ShardWorld::TileSim& ShardWorld::ensureTileAtWorld(float wx, float wy) {
        int ix = 0, iz = 0;
        ixiz_stable(wx, wy, grid_.Cell, ix, iz);
        return ensureTile(ix, iz);
    }

    void ShardWorld::forEachTile(const std::function<void(TileSim&)>& fn) const {
        for (auto& kv : grid_.tiles) fn(*kv.second);
    }

    ShardWorld::TileSim* ShardWorld::tileOfEid(EID eid) {
        auto it = grid_.where.find(eid);
        if (it == grid_.where.end()) return nullptr;
        auto itT = grid_.tiles.find(it->second);
        if (itT == grid_.tiles.end()) return nullptr;
        return itT->second.get();
    }

    const ShardWorld::TileSim* ShardWorld::tileOfEid(EID eid) const {
        auto it = grid_.where.find(eid);
        if (it == grid_.where.end()) return nullptr;
        auto itT = grid_.tiles.find(it->second);
        if (itT == grid_.tiles.end()) return nullptr;
        return itT->second.get();
    }

    // -----------------------------
    // Init / shutdown
    // -----------------------------

    void ShardWorld::init(const WorldConfig& cfg) {
        // Keep config touch points minimal and aligned to what your WorldConfig actually has.
        // If these names differ, change them here only.
        grid_.Cell = (cfg.cellMeters > 0.f) ? cfg.cellMeters : 512.f;
        grid_.Halo = (cfg.haloMeters > 0.f) ? cfg.haloMeters : 24.f;

        aoi_.cellSize = (cfg.aoiCellMeters > 0.f) ? cfg.aoiCellMeters : 192.f;

        interestSrc_.clear();
        interestRadius_ = 0.f;

    }

    void ShardWorld::shutdown() {
        for (auto& kv : grid_.tiles) teardownTileWorld(*kv.second);

        grid_.tiles.clear();
        grid_.where.clear();
        dynDescs_.clear();

        aoi_.cell2ents.clear();
        aoi_.ent2cell.clear();

        interestSrc_.clear();
        interestRadius_ = 0.f;
    }

    void ShardWorld::initTileWorld(TileSim& T) {
        // Your concrete factory (already exists in RiftPhysicsAPI.cpp):
        // std::unique_ptr<IRiftPhysics> MakeBulletPhysics();
        T.phys = RiftPhys::CreateBulletPhysics();
        if (T.phys) T.phys->init();
        T.active = (T.phys != nullptr);
    }

    void ShardWorld::teardownTileWorld(TileSim& T) {
        if (!T.phys) return;

        for (EID eid : T.dynEntities) {
            RF::PhysicsBullet::DestroyEntity(*T.phys, eid);
        }
        for (EID eid : T.staticEntities) {
            RF::PhysicsBullet::DestroyEntity(*T.phys, eid);
        }

        T.dynEntities.clear();
        T.staticEntities.clear();
        T.phys.reset();
        T.active = false;
    }

    // -----------------------------
    // Interest / activation
    // -----------------------------

    void ShardWorld::setPhysicsInterest(const RF::Vec3* src, std::size_t count, float radiusM) {
        interestSrc_.assign(src, src + count);
        interestRadius_ = radiusM;

        for (const auto& p : interestSrc_) {
            int ix = 0, iz = 0;
            ixiz_stable(p.x, p.y, grid_.Cell, ix, iz);

            const float r = std::max(radiusM, grid_.Halo);
            const int tilesR = (int)std::ceil(r / grid_.Cell);

            for (int dz = -tilesR; dz <= tilesR; ++dz) {
                for (int dx = -tilesR; dx <= tilesR; ++dx) {
                    ensureTile(ix + dx, iz + dz);
                }
            }
        }
    }

    // -----------------------------
    // Terrain build (stub until RiftTerrain-bullet exposes enumeration)
    // -----------------------------

    int ShardWorld::buildTerrainFromEnv()
    {
        // ---- 1) Build TerrainConfig from env (with sane defaults) ----
        rterrain_bullet::TerrainConfig tc{};

        if (const char* root = std::getenv("RIFT_TERRAIN_ROOT"); root && root[0])
            tc.folder = root;
        else
            tc.folder = ".\\data\\terrains"; // match your test

        if (const char* s = std::getenv("RIFT_TERRAIN_TILESPAN"); s && s[0])
            tc.tileSpanMeters = std::max(1, std::atoi(s));

        if (const char* s = std::getenv("RIFT_TERRAIN_CHUNKSPAN"); s && s[0])
            tc.chunkSpanMeters = std::max(1, std::atoi(s));

        if (const char* s = std::getenv("RIFT_TERRAIN_MPS"); s && s[0])
            tc.metersPerSample = std::max(0.0001f, (float)std::atof(s));

        if (const char* s = std::getenv("RIFT_TERRAIN_RES"); s && s[0]) {
            const int r = std::max(2, std::atoi(s));
            tc.tileSamplesX = r;
            tc.tileSamplesY = r;
        }

        // Optional bounds
        if (const char* s = std::getenv("RIFT_TERRAIN_MINH"); s && s[0]) tc.minHeight = (float)std::atof(s);
        if (const char* s = std::getenv("RIFT_TERRAIN_MAXH"); s && s[0]) tc.maxHeight = (float)std::atof(s);

        // ---- 2) Init + discover ----
        terrain_.shutdown();
        if (!terrain_.init(tc)) return 0;

        std::vector<rterrain_bullet::TileKey> tiles;
        if (!terrain_.discover_tiles(tiles)) return 0;
        if (tiles.empty()) return 0;

        // ---- 3) For each tile, inject chunks into shard tiles ----
        const int cpa = terrain_.chunks_per_axis();
        int injectedChunks = 0;

        // EID scheme: terrain lives in high-bit range; pack tx/ty/cx/cy into low bits.
        auto packTerrainChunkEid = [](int tx, int ty, int cx, int cy) -> EID {
            // 8 bits each chunk coord supports up to 255; tile coords masked to 7FFF like your PackTerrainEid.
            // This is just an example; you can rework later.
            const std::uint32_t utx = (std::uint32_t)(tx & 0x7FFF);
            const std::uint32_t uty = (std::uint32_t)(ty & 0x7FFF);
            const std::uint32_t ucx = (std::uint32_t)(cx & 0xFF);
            const std::uint32_t ucy = (std::uint32_t)(cy & 0xFF);
            return kEidTerrainBase | (utx << 15) | (uty) ^ (ucx << 8) ^ (ucy);
            };

        for (const auto& tk : tiles)
        {
            for (int cy = 0; cy < cpa; ++cy)
                for (int cx = 0; cx < cpa; ++cx)
                {
                    const auto* ch = terrain_.get_chunk(tk.tx, tk.ty, cx, cy);
                    if (!ch) continue;

                    float oxW = 0.f, oyW = 0.f;
                    terrain_.chunk_origin_world(tk.tx, tk.ty, cx, cy, oxW, oyW);

                    // Decide which shard tile owns this chunk by its origin
                    int ix = 0, iz = 0;
                    ixiz_stable(oxW, oyW, grid_.Cell, ix, iz);

                    TileSim& T = ensureTile(ix, iz);
                    if (!T.phys) continue;

                    const EID eid = packTerrainChunkEid(tk.tx, tk.ty, cx, cy);

                    // origin is WORLD; CreateStaticHeightfield expects "originOrTileSpace" (your comment).
                    // Your phys is tile-local, so pass LOCAL origin.
                    const RF::Vec3 originL = WorldToLocal(RF::Vec3{ oxW, oyW, 0.f }, T.anchorW);

                    const bool ok = RF::PhysicsBullet::CreateStaticHeightfield(
                        *T.phys, eid, ch->hf, originL, RiftPhys::PhysMaterial{}
                    );

                    if (!ok) continue;

                    grid_.where[eid] = SimGrid::key(T.ix, T.iz);
                    T.staticEntities.insert(eid);
                    ++injectedChunks;
                }
        }

        return injectedChunks;
    }


    // -----------------------------
    // Stepping
    // -----------------------------

    void ShardWorld::step(float dt, int /*maxSubsteps*/, float /*fixedDt*/) {
        // 1) rebucket moved entities (before stepping)
        for (auto& kv : grid_.where) {
            (void)maybeRebucketEntity(kv.first);
        }

        // 2) step each tile physics
        for (auto& kv : grid_.tiles) {
            TileSim& T = *kv.second;
            if (!T.active || !T.phys) continue;
            T.phys->step(dt); // your IRiftPhysics only takes dt
        }
    }

    // -----------------------------
    // Dynamic bodies (spawn/despawn)
    // -----------------------------

    void ShardWorld::addCapsule(
        EID eid,
        const RF::Transform& tW,
        float radius,
        float height,
        float mass,
        RF::Physics::MaterialId matId,
        bool kinematic,
        bool ccd,
        const RF::Vec3& centerOffsetLocal
    ) {
        TileSim& T = ensureTileAtWorld(tW.px, tW.py);
        if (!T.phys) return;

        RF::PhysicsBullet::PhysicsSpawnDesc spawn{};
        spawn.position = WorldToLocal(RF::Vec3{ tW.px, tW.py, tW.pz }, T.anchorW);
        spawn.yaw = tW.yaw;
        spawn.centerOffsetLocal = centerOffsetLocal;

        const bool dynamic = !kinematic;

        const bool ok = RF::PhysicsBullet::CreateCapsuleBody(
            *T.phys,
            eid,
            spawn,
            radius,
            height,
            mass,
            matId,
            dynamic,
            kinematic,
            ccd
        );

        if (!ok) return;

        DynBodyDesc d{};
        d.kind = DynBodyDesc::Kind::Capsule;
        d.spawnW.position = RF::Vec3{ tW.px, tW.py, tW.pz };
        d.spawnW.yaw = tW.yaw;
        d.spawnW.centerOffsetLocal = centerOffsetLocal;
        d.radius = radius;
        d.height = height;
        d.mass = mass;
        d.matId = matId;
        d.dynamic = dynamic;
        d.kinematic = kinematic;
        d.ccd = ccd;

        dynDescs_[eid] = d;

        grid_.where[eid] = SimGrid::key(T.ix, T.iz);
        T.dynEntities.insert(eid);

        aoiOnSpawn(eid, tW.px, tW.py);
    }

    void ShardWorld::removeBody(EID eid) {
        TileSim* T = tileOfEid(eid);
        if (T && T->phys) {
            RF::PhysicsBullet::DestroyEntity(*T->phys, eid);
            T->dynEntities.erase(eid);
        }

        grid_.where.erase(eid);
        dynDescs_.erase(eid);
        aoiOnDespawn(eid);
    }

    // -----------------------------
    // Rebucketing
    // -----------------------------

    bool ShardWorld::maybeRebucketEntity(EID eid) {
        auto itWhere = grid_.where.find(eid);
        if (itWhere == grid_.where.end()) return false;

        TileSim* T0 = tileOfEid(eid);
        if (!T0 || !T0->phys) return false;

        RF::PhysicsBullet::Pose pL{};
        if (!RF::PhysicsBullet::GetPose(*T0->phys, eid, pL))
            return false;

        // LOCAL physics pose -> WORLD
        const RF::Vec3 posL{ pL.px, pL.py, pL.pz };
        const RF::Vec3 posW = LocalToWorld(posL, T0->anchorW);

        int nix = 0, niz = 0;
        ixiz_stable(posW.x, posW.y, grid_.Cell, nix, niz);
        const std::int64_t nk = SimGrid::key(nix, niz);

        if (nk == itWhere->second)
            return false;

        auto itDesc = dynDescs_.find(eid);
        if (itDesc == dynDescs_.end())
            return false;

        const DynBodyDesc& d = itDesc->second;

        // Remove from old tile
        RF::PhysicsBullet::DestroyEntity(*T0->phys, eid);
        T0->dynEntities.erase(eid);

        // Create in new tile
        TileSim& T1 = ensureTile(nix, niz);
        if (!T1.phys) {
            grid_.where.erase(eid);
            dynDescs_.erase(eid);
            aoiOnDespawn(eid);
            return true;
        }

        RF::PhysicsBullet::PhysicsSpawnDesc spawn{};
        spawn.position = WorldToLocal(posW, T1.anchorW);
        spawn.yaw = pL.yaw;
        spawn.centerOffsetLocal = d.spawnW.centerOffsetLocal;

        bool ok = false;
        switch (d.kind) {
        case DynBodyDesc::Kind::Capsule:
            ok = RF::PhysicsBullet::CreateCapsuleBody(
                *T1.phys, eid, spawn, d.radius, d.height, d.mass, d.matId, d.dynamic, d.kinematic, d.ccd
            );
            break;
        case DynBodyDesc::Kind::Box:
            ok = RF::PhysicsBullet::CreateBoxBody(
                *T1.phys, eid, spawn, d.halfExtents, d.mass, d.matId, d.dynamic, d.kinematic, d.ccd
            );
            break;
        case DynBodyDesc::Kind::Sphere:
            ok = RF::PhysicsBullet::CreateSphereBody(
                *T1.phys, eid, spawn, d.radius, d.mass, d.matId, d.dynamic, d.kinematic, d.ccd
            );
            break;
        }

        if (!ok) {
            grid_.where.erase(eid);
            dynDescs_.erase(eid);
            aoiOnDespawn(eid);
            return true;
        }

        grid_.where[eid] = nk;
        T1.dynEntities.insert(eid);

        aoiMove(eid, posW.x, posW.y);
        return true;
    }

    // -----------------------------
    // World-space queries (across active tiles)
    // -----------------------------

    bool ShardWorld::raycastWorld(const RaycastWorldQuery& q, RaycastWorldHit& out) const {
        out = {};

        RF::PhysicsBullet::RaycastHit best{};
        const TileSim* bestTile = nullptr;

        for (auto& kv : grid_.tiles) {
            const TileSim& T = *kv.second;
            if (!T.active || !T.phys) continue;

            const RF::Vec3 originL = WorldToLocal(q.originW, T.anchorW);

            RF::PhysicsBullet::RaycastHit hit{};
            const bool ok = RF::PhysicsBullet::RaycastClosest(
                *T.phys,
                originL,
                q.dirUnitW,
                q.maxDist,
                hit,
                q.ignoreEid
            );

            if (!ok || !hit.hit) continue;

            if (!best.hit || hit.fraction < best.fraction) {
                best = hit;
                bestTile = &T;
            }
        }

        if (!best.hit || !bestTile) return false;

        out.hit = true;
        out.eid = best.eid;
        out.fraction = best.fraction;
        out.pointW = LocalToWorld(best.point, bestTile->anchorW);
        out.normalW = best.normal;
        return true;
    }

    bool ShardWorld::capsuleSweepWorld(const CapsuleSweepWorldQuery& q, CapsuleSweepWorldHit& out) const {
        out = {};

        RF::PhysicsBullet::CapsuleSweepHit best{};
        const TileSim* bestTile = nullptr;

        for (auto& kv : grid_.tiles) {
            const TileSim& T = *kv.second;
            if (!T.active || !T.phys) continue;

            const RF::Vec3 fromL = WorldToLocal(q.fromW, T.anchorW);
            const RF::Vec3 toL = WorldToLocal(q.toW, T.anchorW);

            RF::PhysicsBullet::CapsuleSweepHit hit{};
            const bool ok = RF::PhysicsBullet::CapsuleSweepClosest(
                *T.phys,
                fromL,
                toL,
                q.radius,
                q.height,
                hit,
                q.ignoreEid
            );

            if (!ok || !hit.hit) continue;

            if (!best.hit || hit.fraction < best.fraction) {
                best = hit;
                bestTile = &T;
            }
        }

        if (!best.hit || !bestTile) return false;

        out.hit = true;
        out.eid = best.eid;
        out.fraction = best.fraction;
        out.startedOverlapping = best.startedOverlapping;
        out.pointW = LocalToWorld(best.point, bestTile->anchorW);
        out.normalW = best.normal;
        return true;
    }

} // namespace rshard
