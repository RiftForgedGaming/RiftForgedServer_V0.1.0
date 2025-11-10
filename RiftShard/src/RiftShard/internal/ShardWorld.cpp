// File: ShardWorld.cpp
#include "pch.h"
#include "../../../include/RiftShard/ShardWorld.hpp"
#include "../../../include/RiftShard/Config.hpp"
#include <algorithm>
#include <iostream>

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
        SimGrid::ixiz(wx, wy, grid_.Cell, ix, iz);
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

} // namespace rshard
