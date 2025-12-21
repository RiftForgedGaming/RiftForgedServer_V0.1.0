// File: RiftShard/include/RiftShard/ShardWorld.hpp

#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
#include <cmath>
#include <functional>

#include "include/RiftShared/Math.hpp"
#include "include/RiftState/RiftState.hpp"           // RF::Transform
#include "include/TerrainService/TerrainService.hpp" // TerrainService, TerrainTileKey, TerrainTile
#include "include/RiftShared/Physics/PhysicsBridge.hpp"

#include "../../include/RiftShard/Types.hpp"
#include "../../include/RiftShard/Config.hpp"

// riftphys-rust wrapper
#include "include/RiftShared/Physics/PhysicsWorld.hpp"

namespace rshard {

    struct WorldConfig;

    struct CapsuleSweepWorldQuery {
        RF::Vec3 fromW;
        RF::Vec3 toW;
        float    radius;
        float    halfHeight;
        std::uint32_t ignoreEid = 0;
    };

    struct CapsuleSweepWorldHit {
        bool          hit{ false };
        std::uint32_t eid{ 0 };                 // 0 = terrain, otherwise entity id
        float         fraction{ 1.0f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
        bool          startedOverlapping{ false };
    };

    struct RaycastWorldQuery {
        RF::Vec3      originW;
        RF::Vec3      dirUnitW;
        float         maxDist;
        std::uint32_t ignoreEid = 0;
    };

    struct RaycastWorldHit {
        bool          hit{ false };
        std::uint32_t eid{ 0 };                 // 0 = terrain, otherwise entity id
        float         fraction{ 1.0f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
    };

    struct ShardWorld {
        void init(const WorldConfig& cfg);

        int buildTerrainFromEnv();

        struct TileSim {
            TileSim(int ix_, int iz_, float cellMeters);

            int ix = 0;
            int iz = 0;

            std::unique_ptr<RiftPhysRust::World> world;

            float anchorX = 0.f;
            float anchorY = 0.f;
            float anchorZ = 0.f;

            // IMPORTANT:
            // RiftPhys heightfield expects origin to be the *CENTER* in local space.
            // These fields store that CENTER (not min-corner).
            float hfOriginX = 0.f; // centerX (local)
            float hfOriginY = 0.f; // centerY (local)
            float hfSizeX = 0.f;   // width in meters
            float hfSizeY = 0.f;   // height in meters
            bool  hfValid = false;

            std::unordered_map<std::uint32_t, std::uint32_t> bodies;   // eid -> bodyId (1-based)
            std::unordered_set<std::uint32_t> entities;
            std::unordered_map<std::uint32_t, std::uint32_t> body2eid; // bodyId -> eid
            std::unordered_map<std::uint32_t, RF::Vec3> centerOffsetLocal;

            bool active = false;

            // terrain
            bool terrainInstalled = false;
            TerrainTileKey terrainKey{};
        };

        static inline void ixiz_stable(float wx, float wy, float cell, int& ix, int& iz) {
            constexpr float kEps = 1e-4f;
            const float x = (wx > 0.f) ? (wx - kEps) : (wx + kEps);
            const float y = (wy > 0.f) ? (wy - kEps) : (wy + kEps);
            ix = static_cast<int>(std::floor(x / cell));
            iz = static_cast<int>(std::floor(y / cell));
        }

        bool maybeRebucketEntity(std::uint32_t eid);
        bool tryBodyIdForEid(std::uint32_t eid, std::uint32_t& outBodyId) const;

        struct SimGrid {
            float Cell = 512.f;
            float Halo = 24.f;

            std::unordered_map<std::int64_t, std::unique_ptr<TileSim>> tiles;
            std::unordered_map<std::uint32_t, std::int64_t> where;

            static inline std::int64_t key(int ix, int iz) {
                return (static_cast<std::int64_t>(ix) << 32) ^ static_cast<std::uint32_t>(iz);
            }

            static inline void ixiz(float x, float y, float cell, int& ix, int& iz) {
                ix = static_cast<int>(std::floor(x / cell));
                iz = static_cast<int>(std::floor(y / cell));
            }
        };

        struct AoiGrid {
            float cellSize = 192.f;
            std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cell2ents;
            std::unordered_map<std::uint32_t, std::int64_t> ent2cell;

            struct CellCoord { int x, y; };

            static inline std::int64_t pack(int cx, int cy) {
                return (static_cast<std::int64_t>(cx) << 32) ^ static_cast<std::uint32_t>(cy);
            }

            inline CellCoord cell_of(float px, float py) const {
                const float s = cellSize;
                return {
                    static_cast<int>(std::floor(px / s)),
                    static_cast<int>(std::floor(py / s))
                };
            }

            void on_spawn(std::uint32_t eid, float px, float py) { move(eid, px, py); }

            void on_despawn(std::uint32_t eid) {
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

            void move(std::uint32_t eid, float px, float py) {
                const auto cc = cell_of(px, py);
                const std::int64_t key = pack(cc.x, cc.y);

                auto it = ent2cell.find(eid);
                if (it != ent2cell.end() && it->second == key) return;

                if (it != ent2cell.end()) {
                    auto itc = cell2ents.find(it->second);
                    if (itc != cell2ents.end()) {
                        auto& v = itc->second;
                        v.erase(std::remove(v.begin(), v.end(), eid), v.end());
                        if (v.empty()) cell2ents.erase(itc);
                    }
                }

                ent2cell[eid] = key;
                cell2ents[key].push_back(eid);
            }

            void query_circle(float cx, float cy, float radius,
                std::uint32_t max_out,
                std::vector<std::uint32_t>& out_ids) const
            {
                out_ids.clear();
                const float s = cellSize;
                const int minx = static_cast<int>(std::floor((cx - radius) / s));
                const int maxx = static_cast<int>(std::floor((cx + radius) / s));
                const int miny = static_cast<int>(std::floor((cy - radius) / s));
                const int maxy = static_cast<int>(std::floor((cy + radius) / s));

                for (int cyi = miny; cyi <= maxy; ++cyi) {
                    for (int cxi = minx; cxi <= maxx; ++cxi) {
                        const std::int64_t key = pack(cxi, cyi);
                        auto itc = cell2ents.find(key);
                        if (itc == cell2ents.end()) continue;
                        for (std::uint32_t eid : itc->second) {
                            out_ids.push_back(eid);
                            if (out_ids.size() >= max_out) return;
                        }
                    }
                }
            }
        };

        TileSim& ensureTile(int ix, int iz);
        TileSim& ensureTileAtWorld(float wx, float wy);

        void addCapsule(std::uint32_t eid, const RF::Transform& t);
        void removeBody(std::uint32_t eid);

        std::uint32_t          bodyIdForEid(std::uint32_t eid) const;
        RiftPhysRust::World* worldForEid(std::uint32_t eid);
        TileSim* tileOfEid(std::uint32_t eid);

        void aoiOnSpawn(std::uint32_t eid, float px, float py);
        void aoiOnDespawn(std::uint32_t eid);
        void aoiMove(std::uint32_t eid, float px, float py);
        void queryAOI(float cx, float cy, float radius,
            std::uint32_t maxOut,
            std::vector<std::uint32_t>& out) const;

        void forEachTile(const std::function<void(TileSim&)>& fn) const;

        float cellMeters() const { return grid_.Cell; }
        float haloMeters() const { return grid_.Halo; }

        bool capsuleSweepWorld(const CapsuleSweepWorldQuery& q,
            CapsuleSweepWorldHit& outHit);

        bool raycastWorld(const RaycastWorldQuery& q,
            RaycastWorldHit& outHit);

        SimGrid grid_;

    private:
        void initTileWorld(TileSim& T);
        bool installTerrainForTile(TileSim& T, const TerrainTileKey& k);

        TerrainTileKey terrainKeyForWorld(float wx, float wy) const;
        bool ensureTerrainAt(TileSim& T, float wx, float wy);

        float terrainSpanMeters_ = 0.0f;
        bool  terrainReady_ = false;

        AoiGrid        aoi_;
        TerrainService terrain_;
    };

} // namespace rshard
