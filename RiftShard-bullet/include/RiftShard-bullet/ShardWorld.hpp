// File: RiftShard-bullet/include/RiftShard-bullet/ShardWorld.hpp
#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
#include <cmath>
#include <functional>

// Your config/types
#include "Config.hpp"
#include "Types.hpp"
#include "WorldConfig.hpp"
// Terrain owns height buffers / tile discovery
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

// Physics *interface* + bridge helpers (NO bt* anywhere in RiftShard)
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"

// Shared math
#include "include/RiftShared/Math.hpp"
// ---- test / debug accessors (compile-time gated) ----------------------------


namespace rshard {

    // -----------------------------
    // Canonical EID rules
    // -----------------------------
    static constexpr std::uint32_t kEidInvalid = 0u;                 // reserve 0 as invalid
    static constexpr std::uint32_t kEidTerrainBase = 0x8000'0000u;   // example: terrain ids live in high-bit range

    // Stable terrain EID packing (tile-unique)
    static inline std::uint32_t PackTerrainEid(int ix, int iz) noexcept {
        // 15 bits each (signed-ish) is usually enough for huge worlds; adjust if needed
        const std::uint32_t ux = (std::uint32_t)(ix & 0x7FFF);
        const std::uint32_t uz = (std::uint32_t)(iz & 0x7FFF);
        return kEidTerrainBase | (ux << 15) | uz;
    }

    // -----------------------------
    // World-space queries (ShardWorld API)
    // -----------------------------
    struct RaycastWorldQuery {
        RF::Vec3 originW{};
        RF::Vec3 dirUnitW{ 0.f, 0.f, -1.f };
        float    maxDist{ 100000.f };
        std::uint32_t ignoreEid{ kEidInvalid };
    };

    struct RaycastWorldHit {
        bool          hit{ false };
        std::uint32_t eid{ kEidInvalid };
        float         fraction{ 1.f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
    };

    struct CapsuleSweepWorldQuery {
        RF::Vec3 fromW{};
        RF::Vec3 toW{};
        float    radius{ 0.75f };
        float    height{ 1.5f };                 // Bullet convention: cylinder height (NOT half-height)
        std::uint32_t ignoreEid{ kEidInvalid };
        float    allowedPenetration{ 0.02f };    // advisory; bridge/backend may ignore
    };

    struct CapsuleSweepWorldHit {
        bool          hit{ false };
        std::uint32_t eid{ kEidInvalid };
        float         fraction{ 1.f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
        bool          startedOverlapping{ false };
    };

    // -----------------------------
    // ShardWorld
    // -----------------------------
    struct ShardWorld {

        using EID = std::uint32_t;

        void init(const WorldConfig& cfg);
        void shutdown();

        void step(float dt, int maxSubsteps = 1, float fixedDt = 1.f / 120.f);

        // Feed “physics interest sources” (players, bosses, etc.). This is NOT net AOI.
        void setPhysicsInterest(const RF::Vec3* src, std::size_t count, float radiusM);

        // -----------------------------
        // Tile simulation
        // -----------------------------
        struct TileSim {
            int ix = 0, iz = 0;

            // Physics backend for this tile (must be Bullet implementation of IRiftPhysics)
            // IMPORTANT: RiftShard never touches bt*.
            std::unique_ptr<RiftPhys::IRiftPhysics> phys;

            // Tile anchor in world space (for localizing physics)
            RF::Vec3 anchorW{ 0,0,0 };

            bool active = false;

            // Optional: bookkeeping only (NOT ownership of physics objects)
            std::unordered_set<EID> dynEntities;
            std::unordered_set<EID> staticEntities;
        };

        // Stable tile mapping used everywhere to avoid boundary jitter
        static inline void ixiz_stable(float wx, float wy, float cell, int& ix, int& iz) noexcept {
            constexpr float kEps = 1e-4f;
            const float x = (wx >= 0.f) ? (wx - kEps) : (wx + kEps);
            const float y = (wy >= 0.f) ? (wy - kEps) : (wy + kEps);
            ix = (int)std::floor(x / cell);
            iz = (int)std::floor(y / cell);
        }

        // Rebucket dynamic bodies if they moved across tiles (returns true if moved)
        bool maybeRebucketEntity(EID eid);

        // -----------------------------
        // Grid management
        // -----------------------------
        struct SimGrid {
            float Cell = 512.f;
            float Halo = 24.f;

            std::unordered_map<std::int64_t, std::unique_ptr<TileSim>> tiles;
            std::unordered_map<EID, std::int64_t> where; // eid -> tile key

            static inline std::int64_t key(int ix, int iz) noexcept {
                return (std::int64_t(ix) << 32) ^ (std::uint32_t)iz;
            }

            static inline void ixiz(float x, float y, float cell, int& ix, int& iz) noexcept {
                ix = (int)std::floor(x / cell);
                iz = (int)std::floor(y / cell);
            }
        };

        // -----------------------------
        // Minimal AOI grid (physics-interest / local interactions)
        // -----------------------------
        struct AoiGrid {
            float cellSize = 192.f;

            std::unordered_map<std::int64_t, std::vector<EID>> cell2ents;
            std::unordered_map<EID, std::int64_t> ent2cell;

            struct CellCoord { int x, y; };
            static inline std::int64_t pack(int cx, int cy) noexcept {
                return (std::int64_t(cx) << 32) ^ (std::uint32_t)cy;
            }

            inline CellCoord cell_of(float px, float py) const noexcept {
                const float s = cellSize;
                return { (int)std::floor(px / s), (int)std::floor(py / s) };
            }

            void on_spawn(EID eid, float px, float py) { move(eid, px, py); }

            void on_despawn(EID eid) {
                auto it = ent2cell.find(eid);
                if (it == ent2cell.end()) return;

                auto itc = cell2ents.find(it->second);
                if (itc != cell2ents.end()) {
                    auto& v = itc->second;
                    v.erase(std::remove(v.begin(), v.end(), eid), v.end());
                    if (v.empty()) cell2ents.erase(itc);
                }
                ent2cell.erase(it);
            }

            void move(EID eid, float px, float py) {
                const auto cc = cell_of(px, py);
                const std::int64_t k = pack(cc.x, cc.y);

                auto it = ent2cell.find(eid);
                if (it != ent2cell.end() && it->second == k) return;

                if (it != ent2cell.end()) {
                    auto itc = cell2ents.find(it->second);
                    if (itc != cell2ents.end()) {
                        auto& v = itc->second;
                        v.erase(std::remove(v.begin(), v.end(), eid), v.end());
                        if (v.empty()) cell2ents.erase(itc);
                    }
                }

                ent2cell[eid] = k;
                cell2ents[k].push_back(eid);
            }

            void query_circle(float cx, float cy, float radius, std::uint32_t max_out, std::vector<EID>& out_ids) const {
                out_ids.clear();

                const float s = cellSize;
                const int minx = (int)std::floor((cx - radius) / s);
                const int maxx = (int)std::floor((cx + radius) / s);
                const int miny = (int)std::floor((cy - radius) / s);
                const int maxy = (int)std::floor((cy + radius) / s);

                for (int cyi = miny; cyi <= maxy; ++cyi) {
                    for (int cxi = minx; cxi <= maxx; ++cxi) {
                        const std::int64_t k = pack(cxi, cyi);
                        auto itc = cell2ents.find(k);
                        if (itc == cell2ents.end()) continue;

                        for (EID eid : itc->second) {
                            out_ids.push_back(eid);
                            if (out_ids.size() >= max_out) return;
                        }
                    }
                }
            }
        };

        // -----------------------------
        // Tile API
        // -----------------------------
        TileSim& ensureTile(int ix, int iz);
        TileSim& ensureTileAtWorld(float wx, float wy);

        // Terrain build (loads chunks and injects them as statics into appropriate tiles)
        int buildTerrainFromEnv(); // returns # discovered terrain tiles

        // -----------------------------
        // Physics surface (dynamic bodies)
        // -----------------------------
        struct DynBodyDesc {
            // This is the “respawn contract” required for rebucketing.
            enum class Kind : std::uint8_t { Capsule, Box, Sphere } kind{ Kind::Capsule };

            // Spawn/pivot contract
            RF::PhysicsBullet::PhysicsSpawnDesc spawnW{}; // stored as WORLD pivot, yaw, centerOffsetLocal

            // Shape params
            float radius{ 0.5f };
            float height{ 1.0f };          // capsule: cylinder height (Bullet convention)
            RF::Vec3 halfExtents{ 0.5f,0.5f,0.5f }; // box
            // sphere uses radius only

            // Material/dynamics
            float mass{ 75.f };
            RF::Physics::MaterialId matId{};
            bool dynamic{ true };
            bool kinematic{ false };
            bool ccd{ false };
        };

        // Spawn/despawn dynamic capsule (you can add box/sphere variants if needed)
        void addCapsule(EID eid, const RF::Transform& tW, float radius, float height, float mass,
            RF::Physics::MaterialId matId, bool kinematic, bool ccd,
            const RF::Vec3& centerOffsetLocal = RF::Vec3{ 0,0,0 });

        void removeBody(EID eid);

        // -----------------------------
        // AOI surface
        // -----------------------------
        void aoiOnSpawn(EID eid, float px, float py) { aoi_.on_spawn(eid, px, py); }
        void aoiOnDespawn(EID eid) { aoi_.on_despawn(eid); }
        void aoiMove(EID eid, float px, float py) { aoi_.move(eid, px, py); }
        void queryAOI(float cx, float cy, float radius, std::uint32_t maxOut, std::vector<EID>& out) const {
            aoi_.query_circle(cx, cy, radius, maxOut, out);
        }

        void forEachTile(const std::function<void(TileSim&)>& fn) const;

        // -----------------------------
        // World-space query surface
        // -----------------------------
        bool raycastWorld(const RaycastWorldQuery& q, RaycastWorldHit& out) const;
        bool capsuleSweepWorld(const CapsuleSweepWorldQuery& q, CapsuleSweepWorldHit& out) const;

        // -----------------------------
        // Accessors
        // -----------------------------
        float cellMeters() const { return grid_.Cell; }
        float haloMeters() const { return grid_.Halo; }

        SimGrid grid_;
#if defined(RIFT_SHARD_TESTING) || defined(_DEBUG)
        TileSim* debug_tileOfEid(EID eid) { return tileOfEid(eid); }
        const TileSim* debug_tileOfEid(EID eid) const { return tileOfEid(eid); }
#endif
    private:
        // Tile-space conversion (tile-local physics)
        static inline RF::Vec3 WorldToLocal(const RF::Vec3& pW, const RF::Vec3& anchorW) noexcept {
            return RF::Vec3{ pW.x - anchorW.x, pW.y - anchorW.y, pW.z - anchorW.z };
        }
        static inline RF::Vec3 LocalToWorld(const RF::Vec3& pL, const RF::Vec3& anchorW) noexcept {
            return RF::Vec3{ pL.x + anchorW.x, pL.y + anchorW.y, pL.z + anchorW.z };
        }

        void initTileWorld(TileSim& T);
        void teardownTileWorld(TileSim& T);

        // Helpers used by rebucketing
        TileSim* tileOfEid(EID eid);
        const TileSim* tileOfEid(EID eid) const;

        // Respawn contract for dynamics (required to move bodies between tile worlds)
        std::unordered_map<EID, DynBodyDesc> dynDescs_;

        // Terrain system (owns height buffers; physics shapes point into those buffers)
        rterrain_bullet::RiftTerrain terrain_;

        // “interest” AOI grid (not net AOI)
        AoiGrid aoi_;

        // Cached last “interest sources”
        std::vector<RF::Vec3> interestSrc_;
        float interestRadius_{ 0.f };
    };

} // namespace rshard
