#include "pch.h"
#include "../../../include/RiftShard/ShardWorld.hpp"
#include "../../../include/RiftShard/Config.hpp"
#include "include/RiftShared/Physics/PhysicsBridge.hpp"
#include "include/RiftShared/Physics/PhysicsWorld.hpp"
#include <algorithm>
#include <iostream>
#include <filesystem>
#include <regex>
#include <unordered_set>



using std::int64_t;
using std::uint32_t;
namespace Phys = RF::Physics;

// Capsule parameters for player bodies
static constexpr float kCapsuleRadius = 0.75f;
static constexpr float kCapsuleCylH = 1.50f;
static constexpr float kSpawnSkin = 0.10f;

static inline float CapsuleCenterOff() {
    return 0.5f * kCapsuleCylH + kCapsuleRadius + kSpawnSkin;
}

// Forward declarations for local helpers
static bool RaycastGroundZ(const RiftPhysRust::World& world,
    float x, float y,
    float& outZ);

static bool SnapCapsuleToGround(rshard::ShardWorld::TileSim& T,
    uint32_t eid);

static bool SnapCapsuleToHFLocal(rshard::ShardWorld::TileSim& T,
    uint32_t eid);

// === RAW32/PNG directory scan helpers ===
namespace TerrainScan {

    using Key = TerrainTileKey;

    static bool ParseXYPatterned(const std::string& pattern,
        const std::string& stem,
        int& x, int& y)
    {
        {
            std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)",
                std::regex::icase);
            std::smatch m;
            if (std::regex_match(stem, m, re)) {
                x = std::stoi(m[1]);
                y = std::stoi(m[2]);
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
                int a = std::stoi(m[1]);
                int b = std::stoi(m[2]);
                if (firstIsX) {
                    x = a; y = b;
                }
                else {
                    y = a; x = b;
                }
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
            const int64_t kk = TerrainKey(k.x, k.y);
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
            if (ParseXYPatterned(pattern, p.stem().string(), x, y))
                makeKey(x, y);
        }

        std::sort(out.begin(), out.end(),
            [](const Key& a, const Key& b) {
                return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x);
            });
        return out;
    }

} // namespace TerrainScan

namespace rshard {

    // ---- TileSim ctor ----
    ShardWorld::TileSim::TileSim(int ix_, int iz_, float cellMeters)
        : ix(ix_)
        , iz(iz_)
        , world(1024u, 4096u)
        , anchorX(ix_* cellMeters)
        , anchorY(iz_* cellMeters)
        , anchorZ(0.0f)
    {
    }

    void ShardWorld::init(const WorldConfig& cfg) {
        grid_.Cell = cfg.cellMeters;
        grid_.Halo = cfg.haloMeters;
    }

    static inline int64_t GridKey(int ix, int iz) {
        return (static_cast<int64_t>(ix) << 32) ^ static_cast<uint32_t>(iz);
    }

    void ShardWorld::initTileWorld(TileSim& T) {
        if (!T.world.IsValid()) {
            std::cerr << "[ShardWorld] tile world invalid (" << T.ix << "," << T.iz << ")\n";
            return;
        }

        const std::uint64_t key =
            (static_cast<std::uint64_t>(static_cast<int32_t>(T.ix)) << 32)
            ^ static_cast<std::uint32_t>(static_cast<int32_t>(T.iz));

        T.world.SetEpoch(key);
        T.world.SetRngSeed(key ^ 0x9E3779B97F4A7C15ull);
    }

    ShardWorld::TileSim& ShardWorld::ensureTile(int ix, int iz) {
        const int64_t k = GridKey(ix, iz);
        auto it = grid_.tiles.find(k);
        if (it != grid_.tiles.end()) return *it->second;

        auto ts = std::make_unique<TileSim>(ix, iz, grid_.Cell);
        initTileWorld(*ts);

        auto [ins, _] = grid_.tiles.emplace(k, std::move(ts));
        return *ins->second;
    }

    ShardWorld::TileSim& ShardWorld::ensureTileAtWorld(float wx, float wy) {
        int ix = 0, iz = 0;
        ixiz_stable(wx, wy, grid_.Cell, ix, iz);
        return ensureTile(ix, iz);
    }

    int ShardWorld::buildTerrainFromEnv() {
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

        std::vector<TerrainTileKey> keys = TerrainScan::FindTilesInDir(root, pattern);
        if (keys.empty()) keys.push_back({ 0, 0 });

        int loaded = 0;

        for (const auto& k : keys) {
            const TerrainTile& tile = terrain_.GetOrBuild(k);
            if (tile.heights.empty()) continue;

            const float wx = static_cast<float>(k.x) * static_cast<float>(res) * mps;
            const float wy = static_cast<float>(k.y) * static_cast<float>(res) * mps;

            TileSim& T = ensureTileAtWorld(wx, wy);

            // TODO: build static terrain bodies in T.world from `tile`
            (void)T;

            ++loaded;
        }

        std::cout << "[ShardWorld] loaded tiles=" << loaded << " (per-tile RiftPhys worlds)\n";
        return loaded;
    }

    // AOI passthroughs
    void ShardWorld::aoiOnSpawn(uint32_t eid, float px, float py) {
        aoi_.on_spawn(eid, px, py);
    }

    void ShardWorld::aoiOnDespawn(uint32_t eid) {
        aoi_.on_despawn(eid);
    }

    void ShardWorld::aoiMove(uint32_t eid, float px, float py) {
        aoi_.move(eid, px, py);
    }

    void ShardWorld::queryAOI(float cx, float cy, float radius,
        std::uint32_t maxOut,
        std::vector<std::uint32_t>& out) const
    {
        aoi_.query_circle(cx, cy, radius, maxOut, out);
    }

    void ShardWorld::forEachTile(const std::function<void(TileSim&)>& fn) const {
        for (auto& kv : grid_.tiles) {
            fn(*kv.second);
        }
    }

    std::uint32_t ShardWorld::bodyIdForEid(std::uint32_t eid) const {
        auto itTile = grid_.where.find(eid);
        if (itTile == grid_.where.end()) return 0u;

        auto it = grid_.tiles.find(itTile->second);
        if (it == grid_.tiles.end() || !it->second) return 0u;

        const TileSim& T = *it->second;
        auto itB = T.bodies.find(eid);
        if (itB == T.bodies.end()) return 0u;
        return itB->second;
    }

    RiftPhysRust::World* ShardWorld::worldForEid(std::uint32_t eid) {
        TileSim* T = tileOfEid(eid);
        return T ? &T->world : nullptr;
    }

    ShardWorld::TileSim* ShardWorld::tileOfEid(std::uint32_t eid) {
        auto it = grid_.where.find(eid);
        if (it == grid_.where.end()) return nullptr;
        auto jt = grid_.tiles.find(it->second);
        return (jt == grid_.tiles.end()) ? nullptr : jt->second.get();
    }

    void ShardWorld::addCapsule(uint32_t eid, const RF::Transform& t) {
        TileSim& T = ensureTileAtWorld(t.px, t.py);

        RPhysCapsuleBodyDesc desc{};
        desc.pose.pos = RiftPhysRust::MakeVec3(
            t.px - T.anchorX,
            t.py - T.anchorY,
            t.pz
        );
        desc.pose.rot = RiftPhysRust::MakeQuat(0.f, 0.f, 0.f, 1.f);
        desc.vel.lin = RiftPhysRust::MakeVec3(0.f, 0.f, 0.f);
        desc.vel.ang = RiftPhysRust::MakeVec3(0.f, 0.f, 0.f);

        desc.radius = kCapsuleRadius;
        desc.half_height = 0.5f * kCapsuleCylH;
        desc.mass = 1.0f;
        desc.body_type = RPHYS_BODY_DYNAMIC;

        desc.material.mu_static = 0.9f;
        desc.material.mu_dynamic = 0.8f;
        desc.material.restitution = 0.0f;

        desc.user_tag = eid;

        const std::uint32_t bodyId = T.world.AddCapsule(desc);
        if (bodyId != 0u) {
            T.bodies[eid] = bodyId;
            T.entities.insert(eid);

            SnapCapsuleToGround(T, eid);
        }

        aoiOnSpawn(eid, t.px, t.py);
        grid_.where[eid] = GridKey(T.ix, T.iz);
    }

    void ShardWorld::removeBody(uint32_t eid) {
        TileSim* T = tileOfEid(eid);
        if (T) {
            auto it = T->bodies.find(eid);
            if (it != T->bodies.end()) {
                T->world.RemoveBody(it->second);
                T->bodies.erase(it);
            }
            T->entities.erase(eid);
            grid_.where.erase(eid);
        }
        aoiOnDespawn(eid);
    }

    bool ShardWorld::maybeRebucketEntity(uint32_t eid) {
        TileSim* T = tileOfEid(eid);
        if (!T) return false;

        auto itB = T->bodies.find(eid);
        if (itB == T->bodies.end()) return false;
        const std::uint32_t bodyId = itB->second;

        RPhysIsometry pose{};
        if (!T->world.GetPose(bodyId, pose)) return false;

        const float safe = grid_.Cell * 0.5f - grid_.Halo;
        const bool outX = (pose.pos.x < -safe) || (pose.pos.x > safe);
        const bool outY = (pose.pos.y < -safe) || (pose.pos.y > safe);
        if (!outX && !outY) return false;

        const float worldX = pose.pos.x + T->anchorX;
        const float worldY = pose.pos.y + T->anchorY;
        const float worldZ = pose.pos.z + T->anchorZ;

        int ixNew = 0, izNew = 0;
        ixiz_stable(worldX, worldY, grid_.Cell, ixNew, izNew);
        if (ixNew == T->ix && izNew == T->iz) return false;

        TileSim& Tdst = ensureTile(ixNew, izNew);

        RPhysVelocity vel{};
        T->world.GetVelocity(bodyId, vel);
        T->world.RemoveBody(bodyId);
        T->bodies.erase(itB);
        T->entities.erase(eid);

        RPhysCapsuleBodyDesc desc{};
        desc.pose.pos = RiftPhysRust::MakeVec3(
            worldX - Tdst.anchorX,
            worldY - Tdst.anchorY,
            worldZ
        );
        desc.pose.rot = pose.rot;
        desc.vel = vel;

        desc.radius = kCapsuleRadius;
        desc.half_height = 0.5f * kCapsuleCylH;
        desc.mass = 1.0f;
        desc.body_type = RPHYS_BODY_DYNAMIC;

        desc.material.mu_static = 0.9f;
        desc.material.mu_dynamic = 0.8f;
        desc.material.restitution = 0.0f;

        desc.user_tag = eid;

        const std::uint32_t newBodyId = Tdst.world.AddCapsule(desc);
        if (newBodyId == 0u) return false;

        Tdst.bodies[eid] = newBodyId;
        Tdst.entities.insert(eid);
        grid_.where[eid] = GridKey(ixNew, izNew);

        SnapCapsuleToHFLocal(Tdst, eid);
        return true;
    }

    bool ShardWorld::capsuleSweepWorld(
        const CapsuleSweepWorldQuery& q,
        CapsuleSweepWorldHit& outHit)
    {
        outHit = CapsuleSweepWorldHit{};

        RF::Vec3 p0 = q.fromW;
        RF::Vec3 p1 = q.toW;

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

        // Collect tiles along the sweep path
        for (const auto& pw : pts) {
            TileSim& T = ensureTileAtWorld(pw.x, pw.y);
            if (!already(&T)) tiles.push_back(&T);
        }

        const std::uint32_t ignoreBody =
            (q.ignoreEid != 0) ? bodyIdForEid(q.ignoreEid) : 0;

        float bestFrac = 1.0f;
        bool  anyHit = false;
        Phys::CapsuleSweepHit best{};
        TileSim* bestTile = nullptr;

        for (TileSim* T : tiles) {
            RF::Vec3 fromL{
                q.fromW.x - T->anchorX,
                q.fromW.y - T->anchorY,
                q.fromW.z - T->anchorZ,
            };
            RF::Vec3 toL{
                q.toW.x - T->anchorX,
                q.toW.y - T->anchorY,
                q.toW.z - T->anchorZ,
            };

            Phys::CapsuleSweepHit h{};
            if (!Phys::CapsuleSweepClosest(
                T->world,
                fromL, toL,
                q.radius, q.halfHeight,
                h, ignoreBody))
            {
                continue;
            }

            if (!h.hit) continue;
            if (h.fraction < bestFrac) {
                bestFrac = h.fraction;
                best = h;
                bestTile = T;
                anyHit = true;
            }
        }

        if (!anyHit || !bestTile)
            return false;

        outHit.hit = true;
        outHit.eid = best.body;    // for now: bodyId == eid (user_tag mapping later)
        outHit.fraction = best.fraction;
        outHit.startedOverlapping = best.startedOverlapping;

        outHit.pointW = RF::Vec3{
            best.point.x + bestTile->anchorX,
            best.point.y + bestTile->anchorY,
            best.point.z + bestTile->anchorZ
        };
        outHit.normalW = best.normal;

        return true;
    }


    bool ShardWorld::raycastWorld(
        const RaycastWorldQuery& q,
        RaycastWorldHit& outHit)
    {
        outHit = RaycastWorldHit{};

        RF::Vec3 dir = q.dirUnitW;
        const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (len <= 0.f) return false;

        dir.x /= len;
        dir.y /= len;
        dir.z /= len;

        RF::Vec3 endW{
            q.originW.x + dir.x * q.maxDist,
            q.originW.y + dir.y * q.maxDist,
            q.originW.z + dir.z * q.maxDist
        };

        RF::Vec3 pts[5] = {
            q.originW,
            { q.originW.x + (endW.x - q.originW.x) * 0.25f,
              q.originW.y + (endW.y - q.originW.y) * 0.25f,
              q.originW.z + (endW.z - q.originW.z) * 0.25f },
            { q.originW.x + (endW.x - q.originW.x) * 0.50f,
              q.originW.y + (endW.y - q.originW.y) * 0.50f,
              q.originW.z + (endW.z - q.originW.z) * 0.50f },
            { q.originW.x + (endW.x - q.originW.x) * 0.75f,
              q.originW.y + (endW.y - q.originW.y) * 0.75f,
              q.originW.z + (endW.z - q.originW.z) * 0.75f },
            endW
        };

        std::vector<TileSim*> tiles;
        tiles.reserve(8);

        auto already = [&](TileSim* t) {
            return std::find(tiles.begin(), tiles.end(), t) != tiles.end();
            };

        // Collect tiles along ray
        for (const auto& pw : pts) {
            TileSim& T = ensureTileAtWorld(pw.x, pw.y);
            if (!already(&T)) tiles.push_back(&T);
        }

        const std::uint32_t ignoreBody =
            (q.ignoreEid != 0) ? bodyIdForEid(q.ignoreEid) : 0;

        float bestFrac = 1.0f;
        bool  anyHit = false;
        Phys::RaycastHit best{};
        TileSim* bestTile = nullptr;

        for (TileSim* T : tiles) {
            // Convert origin to tile-local space; direction stays the same
            RF::Vec3 originL{
                q.originW.x - T->anchorX,
                q.originW.y - T->anchorY,
                q.originW.z - T->anchorZ
            };

            Phys::RaycastHit hit{};
            if (!Phys::RaycastClosest(T->world, originL, dir, q.maxDist, hit, ignoreBody))
                continue;

            if (!hit.hit) continue;
            if (hit.fraction < bestFrac) {
                bestFrac = hit.fraction;
                best = hit;
                bestTile = T;
                anyHit = true;
            }
        }

        if (!anyHit || !bestTile)
            return false;

        outHit.hit = true;
        outHit.eid = best.body;     // TODO: swap to user_tag->eid mapping once exposed
        outHit.fraction = best.fraction;

        outHit.pointW = RF::Vec3{
            best.point.x + bestTile->anchorX,
            best.point.y + bestTile->anchorY,
            best.point.z + bestTile->anchorZ
        };
        outHit.normalW = best.normal;

        return true;
    }

} // namespace rshard

// ---- RiftPhys helpers ----

static bool RaycastGroundZ(
    RiftPhysRust::World& world,
    float x, float y,
    float& outZ)
{
    RF::Vec3 origin{ x, y, 50000.0f };
    RF::Vec3 dir{ 0.0f, 0.0f, -1.0f };

    Phys::RaycastHit hit{};
    if (!Phys::RaycastClosest(world, origin, dir, 100000.0f, hit, 0))
        return false;

    outZ = hit.point.z;
    return true;
}


static bool SnapCapsuleToGround(rshard::ShardWorld::TileSim& T,
    uint32_t eid)
{
    auto itB = T.bodies.find(eid);
    if (itB == T.bodies.end()) return false;

    const std::uint32_t bodyId = itB->second;

    RPhysIsometry pose{};
    if (!T.world.GetPose(bodyId, pose)) return false;

    float groundZ = 0.f;
    if (!RaycastGroundZ(T.world, pose.pos.x, pose.pos.y, groundZ)) return false;

    pose.pos.z = groundZ + CapsuleCenterOff();

    RPhysVelocity vel{};
    vel.lin = RiftPhysRust::MakeVec3(0.f, 0.f, 0.f);
    vel.ang = RiftPhysRust::MakeVec3(0.f, 0.f, 0.f);

    bool okPose = T.world.SetPose(bodyId, pose);
    bool okVel = T.world.SetVelocity(bodyId, vel);
    return okPose && okVel;
}

static bool SnapCapsuleToHFLocal(rshard::ShardWorld::TileSim& T,
    uint32_t eid)
{
    auto itB = T.bodies.find(eid);
    if (itB == T.bodies.end()) return false;

    const std::uint32_t bodyId = itB->second;

    RPhysIsometry pose{};
    if (!T.world.GetPose(bodyId, pose)) return false;

    float groundZ = 0.f;
    if (!RaycastGroundZ(T.world, pose.pos.x, pose.pos.y, groundZ)) return false;

    pose.pos.z = groundZ + CapsuleCenterOff();
    return T.world.SetPose(bodyId, pose);
}
