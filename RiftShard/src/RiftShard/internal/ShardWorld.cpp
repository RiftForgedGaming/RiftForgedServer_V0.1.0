// File: ShardWorld.cpp
#include "pch.h"
#include "../../../include/RiftShard/ShardWorld.hpp"
#include "../../../include/RiftShard/Config.hpp"
#include <algorithm>
#include <iostream>
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>

// Needed for the scan helpers
#include <filesystem>
#include <regex>
#include <unordered_set>
#include <algorithm>

// Make sure the tile key/type and TerrainKey(...) are visible
#include "src/terrain/TerrainService/TerrainService.hpp"
#include <BulletCollision/CollisionShapes/btCapsuleShape.h>
static bool RaycastGroundZ(btDynamicsWorld* w, float x, float y, float& outZ) {
    if (!w) return false;
    const btVector3 from(x, y, btScalar(+50000));
    const btVector3 to(x, y, btScalar(-50000));
    struct OnlyStatics : btCollisionWorld::ClosestRayResultCallback {
        OnlyStatics(const btVector3& f, const btVector3& t) : btCollisionWorld::ClosestRayResultCallback(f, t) {
            m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
            m_collisionFilterMask = btBroadphaseProxy::StaticFilter
                | btBroadphaseProxy::DefaultFilter
                | btBroadphaseProxy::AllFilter;
        }
    } cb(from, to);
    w->rayTest(from, to, cb);
    if (!cb.hasHit()) return false;
    outZ = (float)cb.m_hitPointWorld.getZ();
    return true;
}
static constexpr float kCapsuleRadius = 0.75f;
static constexpr float kCapsuleCylH = 1.50f;
static constexpr float kSpawnSkin = 0.10f;
static inline  float  CapsuleCenterOff() { return 0.5f * kCapsuleCylH + kCapsuleRadius + kSpawnSkin; }
// Sweep a Z-up capsule straight down at LOCAL (tile) X/Y to find a safe center-Z.
// Returns true if we found a plausible ground Z; outCenterZ is the capsule center height.
static bool SweepCapsuleDown(btDynamicsWorld* w, float x, float y, float& outCenterZ) {
    if (!w) return false;

    // Z-up capsule (Bullet has btCapsuleShapeZ for that)
    btCapsuleShapeZ cap(kCapsuleRadius, kCapsuleCylH);
    cap.setMargin(btScalar(0.0));

    btTransform from, to;
    from.setIdentity(); to.setIdentity();
    from.setOrigin(btVector3(x, y, 1000.0));   // high above
    to.setOrigin  (btVector3(x, y, -1000.0));  // far below

    btCollisionWorld::ClosestConvexResultCallback cb(from.getOrigin(), to.getOrigin());
    cb.m_collisionFilterMask = 0xFFFF; // be permissive; terrain should be StaticFilter anyway

    w->convexSweepTest(static_cast<const btConvexShape*>(&cap), from, to, cb);

    // Also do a raycast to statics; use it as tie-breaker on steep seams
    float rayGroundZ = 0.0f;
    const bool rayOk = RaycastGroundZ(w, x, y, rayGroundZ);

    if (cb.hasHit()) {
        const btScalar frac = cb.m_closestHitFraction;
        const float sweepCenterZ =
            (float)(from.getOrigin().getZ() + (to.getOrigin().getZ() - from.getOrigin().getZ()) * frac);

        // Prefer ray if sweep looks off from heightfield by a noticeable delta
        if (rayOk && std::fabs((rayGroundZ + CapsuleCenterOff()) - sweepCenterZ) > 1.0f) {
            outCenterZ = rayGroundZ + CapsuleCenterOff();
            return true;
        }
        // Otherwise nudge slightly above contact to avoid tiny interpenetrations
        outCenterZ = sweepCenterZ + 0.02f;
        return true;
    }

    if (rayOk) {
        outCenterZ = rayGroundZ + CapsuleCenterOff();
        return true;
    }
    return false;
}

// Snap a capsule's local Z in tile T to the heightfield using your existing helpers.
static bool SnapCapsuleToHFLocal(rshard::ShardWorld::TileSim& T, btRigidBody* rb) {
    if (!rb) return false;
    btDynamicsWorld* w = T.world.raw();
    if (!w) return false;

    const btTransform tfLocal = rb->getWorldTransform(); // already LOCAL in T
    const btVector3   pLocal = tfLocal.getOrigin();

    float centerZ = 0.0f;
    // SweepCapsuleDown expects LOCAL (tile space) X/Y.
    if (SweepCapsuleDown(w, (float)pLocal.x(), (float)pLocal.y(), centerZ)) {
        btTransform fix = tfLocal;
        fix.setOrigin(btVector3(pLocal.x(), pLocal.y(), centerZ));
        rb->setWorldTransform(fix);
        rb->setInterpolationWorldTransform(fix);
        rb->activate(true);
        return true;
    }
    // Fallback to raycast if sweep fails (very steep edge cases)
    float groundZ = 0.0f;
    if (RaycastGroundZ(w, (float)pLocal.x(), (float)pLocal.y(), groundZ)) {
        btTransform fix = tfLocal;
        fix.setOrigin(btVector3(pLocal.x(), pLocal.y(), groundZ + CapsuleCenterOff()));
        rb->setWorldTransform(fix);
        rb->setInterpolationWorldTransform(fix);
        rb->activate(true);
        return true;
    }
    return false;
}



static bool SnapCapsuleToGround(btDynamicsWorld* w, btRigidBody* rb) {
    if (!w || !rb) return false;
    const btTransform cur = rb->getWorldTransform();
    const btVector3 o = cur.getOrigin();
    float groundZ; if (!RaycastGroundZ(w, (float)o.x(), (float)o.y(), groundZ)) return false;
    btTransform tf = cur; tf.setOrigin(btVector3(o.x(), o.y(), groundZ + CapsuleCenterOff()));
    rb->setWorldTransform(tf); rb->setInterpolationWorldTransform(tf);
    rb->setLinearVelocity(btVector3(0, 0, 0)); rb->activate(true);
    return true;
}

// === RAW32 directory scan helpers (header-only) ===
namespace TerrainScan {
    using Key = TerrainTileKey;  // if yours is namespaced, use: using Key = TerrainService::TerrainTileKey;

    static bool ParseXYPatterned(const std::string& pattern,
        const std::string& stem,
        int& x, int& y)
    {
        {
            std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
            std::smatch m;
            if (std::regex_match(stem, m, re)) {
                x = std::stoi(m[1]); y = std::stoi(m[2]);
                return true;
            }
        }
        const size_t px = pattern.find("{x}");
        const size_t py = pattern.find("{y}");
        if (px != std::string::npos && py != std::string::npos) {
            const bool firstIsX = px < py;
            std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)");
            std::smatch m;
            if (std::regex_match(stem, m, re)) {
                int a = std::stoi(m[1]), b = std::stoi(m[2]);
                if (firstIsX) { x = a; y = b; }
                else { y = a; x = b; }
                return true;
            }
        }
        return false;
    }

    static std::vector<Key> FindTilesInDir(const std::filesystem::path& root,
        const std::string& pattern)
    {
        std::vector<Key> out;
        if (!std::filesystem::exists(root)) return out;

        std::unordered_set<int64_t> seen;
        auto makeKey = [&](int x, int y) {
            Key k{ x, y };
            const int64_t kk = TerrainKey(k.x, k.y);   // provided by TerrainService
            if (seen.insert(kk).second) out.push_back(k);
            };

        for (auto& e : std::filesystem::directory_iterator(root)) {
            if (!e.is_regular_file()) continue;
            const auto p = e.path();
            const bool ok = !p.has_extension()
                || p.extension() == ".raw"
                || p.extension() == ".r32"
                || p.extension() == ".bin"
                || p.extension() == ".png";
            if (!ok) continue;

            int x = 0, y = 0;
            if (ParseXYPatterned(pattern, p.stem().string(), x, y)) makeKey(x, y);
        }

        std::sort(out.begin(), out.end(),
            [](const Key& a, const Key& b) { return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x); });
        return out;
    }
} // namespace TerrainScan


namespace rshard {

    void ShardWorld::init(const WorldConfig& cfg) {
        grid_.Cell = cfg.cellMeters;
        grid_.Halo = cfg.haloMeters;
    }

    static inline int64_t GridKey(int ix, int iz) {
        return (int64_t(ix) << 32) ^ (uint32_t)iz;
    }

    void ShardWorld::initTileWorld(TileSim& T) {
        RFPhys::World::CreateDesc desc{};
        desc.gravity = { 0,0,-9.81f };
        desc.enableMultithread = true;
        desc.solverPoolSize = 8;
        if (!T.world.init(desc)) {
            std::cerr << "[ShardWorld] tile init failed (" << T.ix << "," << T.iz << ")\n";
        }
    }

    rshard::ShardWorld::TileSim& rshard::ShardWorld::ensureTile(int ix, int iz) {
        const int64_t k = GridKey(ix, iz);
        auto it = grid_.tiles.find(k);
        if (it != grid_.tiles.end()) return *it->second;

        auto ts = std::make_unique<TileSim>();
        ts->ix = ix; ts->iz = iz;
        ts->anchor = btVector3(ix * grid_.Cell, iz * grid_.Cell, 0.0f);
        initTileWorld(*ts);

        auto [ins, _] = grid_.tiles.emplace(k, std::move(ts));
        return *ins->second;
    }

    rshard::ShardWorld::TileSim& rshard::ShardWorld::ensureTileAtWorld(float wx, float wy) {
        int ix = 0, iz = 0;
        ixiz_stable(wx, wy, grid_.Cell, ix, iz);
        return ensureTile(ix, iz);
    }

    int ShardWorld::buildTerrainFromEnv() {
        // Read env (same semantics as server)
        const char* rootEnv = std::getenv("RIFT_TERRAIN_ROOT");
        const char* resEnv = std::getenv("RIFT_TERRAIN_RES");
        const char* mpsEnv = std::getenv("RIFT_TERRAIN_MPS");
        const char* patEnv = std::getenv("RIFT_TERRAIN_PATTERN");
        const char* rngEnv = std::getenv("RIFT_TERRAIN_HEIGHTRNG");
        const char* hofEnv = std::getenv("RIFT_TERRAIN_HOFF");
        const char* prfEnv = std::getenv("RIFT_TERRAIN_PREFERRAW");

        std::string root = rootEnv ? rootEnv : "Terrains";
        int   res = resEnv ? std::max(2, atoi(resEnv)) : 4096;
        float mps = mpsEnv ? (float)atof(mpsEnv) : 1.0f;
        std::string pattern = patEnv ? patEnv : "hm_{x}_{y}";
        float hrng = rngEnv ? (float)atof(rngEnv) : 300.0f;
        float hoff = hofEnv ? (float)atof(hofEnv) : 0.0f;
        bool  pref = prfEnv ? (atoi(prfEnv) != 0) : true;

        terrain_.Init(root, mps, res, pattern + ".png", "hm_{x}_{y}.raw", pref, hrng, hoff, 1337ull);

        // scan dir with the TerrainService helper
        std::vector<TerrainTileKey> keys = TerrainScan::FindTilesInDir(root, pattern);
        if (keys.empty()) keys.push_back({ 0,0 });

        int loaded = 0;
        for (const auto& k : keys) {
            const TerrainTile& tile = terrain_.GetOrBuild(k);
            if (tile.heights.empty()) continue;

            // world anchor from RAW32 transform
            const float wx = (float)(k.x) * (float)res * mps;
            const float wy = (float)(k.y) * (float)res * mps;

            TileSim& T = ensureTileAtWorld(wx, wy);
            auto* wTile = T.world.raw();

            // Add heightfield to tile world (Z-up = 2)
            TerrainBulletObjects objs = terrain_.AddToBulletWorld(tile, wTile, /*upAxis*/2, /*friction*/0.9f);
            if (objs.body) {
                // Force terrain to be true STATIC so sweeps don't pick it up as Default.
                btCollisionObject* o = objs.body;

                int flags = o->getCollisionFlags();
                flags |= btCollisionObject::CF_STATIC_OBJECT;
                flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
                o->setCollisionFlags(flags);

                const short group = btBroadphaseProxy::StaticFilter;
                const short mask = btBroadphaseProxy::AllFilter;

                if (btRigidBody* rb = btRigidBody::upcast(o)) {
                    wTile->removeRigidBody(rb);
                    wTile->addRigidBody(rb, group, mask);
                }
                else {
                    wTile->removeCollisionObject(o);
                    wTile->addCollisionObject(o, group, mask);
                }
                wTile->updateSingleAabb(o);

                T.statics.push_back(o);
                ++loaded;
            }
        }
        std::cout << "[ShardWorld] loaded tiles=" << loaded << " (per-tile worlds)\n";
        return loaded;
    }
    // src/RiftShard/internal/ShardWorld.cpp

    void ShardWorld::addCapsule(uint32_t eid, const RF::Transform& t) {
        TileSim& T = ensureTileAtWorld(t.px, t.py);
        auto* w = T.world.raw();

        const float radius = 0.75f, height = 1.5f;
        RFPhys::float3 p{ t.px - (float)T.anchor.x(), t.py - (float)T.anchor.y(), t.pz };
        RFPhys::quat q{}; q.w = 1.0f;

        T.world.addCapsule(eid, radius, height, p, q,
            /*mass*/1.0f,
            /*group*/ btBroadphaseProxy::CharacterFilter,
            /*mask*/  btBroadphaseProxy::AllFilter,
            /*ccd*/false);

        if (btRigidBody* rb = findBody(eid)) {
            rb->setUserIndex((int)eid);
            SnapCapsuleToGround(w, rb); // you already have this helper in TU; move it here if needed
        }
        aoiOnSpawn(eid, t.px, t.py);
        grid_.where[eid] = GridKey(T.ix, T.iz);
        T.entities.insert(eid);
    }

    void ShardWorld::removeBody(uint32_t eid) {
        if (TileSim* T = tileOfEid(eid)) {
            if (btRigidBody* rb = findBody(eid)) {
                T->world.raw()->removeRigidBody(rb);
                if (auto* ms = rb->getMotionState()) delete ms;
                if (auto* sh = rb->getCollisionShape()) delete sh;
                delete rb;
            }
            T->entities.erase(eid);
            grid_.where.erase(eid);
        }
        aoiOnDespawn(eid);
    }

    btRigidBody* ShardWorld::findBody(uint32_t eid) {
        if (TileSim* T = tileOfEid(eid)) {
            auto* w = T->world.raw();
            auto& arr = w->getCollisionObjectArray();
            for (int i = 0, n = arr.size(); i < n; ++i)
                if (auto* rb = btRigidBody::upcast(arr[i]))
                    if (rb->getUserIndex() == (int)eid) return rb;
        }
        return nullptr;
    }

    btDynamicsWorld* ShardWorld::worldForEid(uint32_t eid) {
        if (TileSim* T = tileOfEid(eid)) return T->world.raw();
        return nullptr;
    }

    rshard::ShardWorld::TileSim* rshard::ShardWorld::tileOfEid(uint32_t eid) {
        auto it = grid_.where.find(eid);
        if (it == grid_.where.end()) return nullptr;
        auto jt = grid_.tiles.find(it->second);
        return jt == grid_.tiles.end() ? nullptr : jt->second.get();
    }

    // AOI passthroughs
    void ShardWorld::aoiOnSpawn(uint32_t eid, float px, float py) { aoi_.on_spawn(eid, px, py); }
    void ShardWorld::aoiOnDespawn(uint32_t eid) { aoi_.on_despawn(eid); }
    void ShardWorld::aoiMove(uint32_t eid, float px, float py) { aoi_.move(eid, px, py); }

    void ShardWorld::queryAOI(float cx, float cy, float radius, uint32_t maxOut, std::vector<uint32_t>& out) const {
        aoi_.query_circle(cx, cy, radius, maxOut, out);
    }
    void rshard::ShardWorld::forEachTile(const std::function<void(TileSim&)>& fn) const {
        for (auto& kv : grid_.tiles) {
            fn(*kv.second);
        }
    }
    
    bool ShardWorld::maybeRebucketEntity(uint32_t eid) {
        TileSim* T = tileOfEid(eid);
        if (!T) return false;
        btDynamicsWorld* w = T->world.raw();
        btRigidBody* rb = findBody(eid);
        if (!rb || !w) return false;

        const btTransform tfLocal = rb->getWorldTransform();
        const btVector3   pLocal = tfLocal.getOrigin();

        const float safe = (float)grid_.Cell * 0.5f - grid_.Halo;
        const bool outX = (pLocal.x() < -safe) || (pLocal.x() > safe);
        const bool outY = (pLocal.y() < -safe) || (pLocal.y() > safe);
        if (!outX && !outY) return false;

        // WORLD position before rebase
        const btVector3 pWorld = pLocal + T->anchor;

        int ixNew = 0, izNew = 0;
        ixiz_stable((float)pWorld.x(), (float)pWorld.y(), grid_.Cell, ixNew, izNew);
        if (ixNew == T->ix && izNew == T->iz) return false;

        TileSim& Tdst = ensureTile(ixNew, izNew);
        btDynamicsWorld* wDst = Tdst.world.raw();

        // Detach from source, rebase to destination LOCAL space
        btTransform tfNew = tfLocal;
        tfNew.setOrigin(pWorld - Tdst.anchor);

        w->removeRigidBody(rb);
        rb->setWorldTransform(tfNew);
        rb->setInterpolationWorldTransform(tfNew);
        rb->activate(true);
        wDst->addRigidBody(rb, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);

        // Update membership
        T->entities.erase(eid);
        Tdst.entities.insert(eid);
        grid_.where[eid] = ((int64_t)ixNew << 32) ^ (uint32_t)izNew;

        // === NEW: snap Z to destination heightfield to avoid mid-air seam pops ===
        // Only for capsules / characters (optional filter)
        if (btCollisionShape* sh = rb->getCollisionShape()) {
            const int ty = sh->getShapeType();
            if (ty == CAPSULE_SHAPE_PROXYTYPE /* || ty == CONVEX_SHAPE_PROXYTYPE */) {
                (void)SnapCapsuleToHFLocal(Tdst, rb);
            }
        }
        else {
            (void)SnapCapsuleToHFLocal(Tdst, rb);
        }

        return true;
    }


} // namespace rshard
