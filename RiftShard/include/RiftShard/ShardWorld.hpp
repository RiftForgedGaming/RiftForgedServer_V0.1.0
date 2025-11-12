// include/RiftShard/ShardWorld.hpp
#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
#include <cmath>
#include <functional>

#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btCapsuleShape.h>

#include "include/RiftPhys/RiftPhysAPI.hpp"
#include "src/terrain/TerrainService/TerrainService.hpp"  // TerrainService, TerrainTileKey, TerrainKey
#include "include/RiftState/RiftState.hpp"                // RF::Transform
#include "../../include/RiftShard/Types.hpp"
#include "../../include/RiftShard/Config.hpp"

namespace rshard {
    struct WorldConfig;

    // Thin container for per-tile Bullet worlds + AOI + terrain hookup
    struct ShardWorld {
        void init(const WorldConfig& cfg);
        // ---- Tile world ----
        struct TileSim {
            int ix = 0, iz = 0;
            RFPhys::World world;
            btVector3 anchor{ 0,0,0 };
            std::vector<btCollisionObject*> statics;
            std::unordered_set<uint32_t> entities;
            bool active = false; // <— add this
        };
        static inline void ixiz_stable(float wx, float wy, float cell, int& ix, int& iz) {
            constexpr float kEps = 1e-4f;
            const float x = (wx >= 0.f) ? (wx - kEps) : (wx + kEps);
            const float y = (wy >= 0.f) ? (wy - kEps) : (wy + kEps);
            ix = (int)std::floor(x / cell);
            iz = (int)std::floor(y / cell);
        }
        bool maybeRebucketEntity(uint32_t eid);

        struct SimGrid {
            float Cell = 512.f;
            float Halo = 24.f;
            std::unordered_map<int64_t, std::unique_ptr<TileSim>> tiles;
            std::unordered_map<uint32_t, int64_t> where;
            static inline int64_t key(int ix, int iz) { return (int64_t(ix) << 32) ^ (uint32_t)iz; }
            static inline void ixiz(float x, float y, float cell, int& ix, int& iz) {
                ix = (int)std::floor(x / cell);
                iz = (int)std::floor(y / cell);
            }
        };

        // ---- Minimal AOI grid (cell size configurable) ----
        struct AoiGrid {
            float cellSize = 192.f; // match server AOI cell (RFK::AOI_CELL_M)
            std::unordered_map<int64_t, std::vector<uint32_t>> cell2ents;
            std::unordered_map<uint32_t, int64_t> ent2cell;
            struct CellCoord { int x, y; };
            static inline int64_t pack(int cx, int cy) { return (int64_t(cx) << 32) ^ (uint32_t)cy; }
            inline CellCoord cell_of(float px, float py) const {
                const float s = cellSize;
                return { (int)std::floor(px / s), (int)std::floor(py / s) };
            }
            void on_spawn(uint32_t eid, float px, float py) { move(eid, px, py); }
            void on_despawn(uint32_t eid) {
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
            void move(uint32_t eid, float px, float py) {
                const auto cc = cell_of(px, py);
                const int64_t key = pack(cc.x, cc.y);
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
            void query_circle(float cx, float cy, float radius, uint32_t max_out, std::vector<uint32_t>& out_ids) const {
                out_ids.clear();
                const float s = cellSize;
                const int minx = (int)std::floor((cx - radius) / s);
                const int maxx = (int)std::floor((cx + radius) / s);
                const int miny = (int)std::floor((cy - radius) / s);
                const int maxy = (int)std::floor((cy + radius) / s);
                for (int cyi = miny; cyi <= maxy; ++cyi) {
                    for (int cxi = minx; cxi <= maxx; ++cxi) {
                        const int64_t key = pack(cxi, cyi);
                        auto itc = cell2ents.find(key);
                        if (itc == cell2ents.end()) continue;
                        for (uint32_t eid : itc->second) {
                            out_ids.push_back(eid);
                            if (out_ids.size() >= max_out) return;
                        }
                    }
                }
            }
        };

        // API
        TileSim& ensureTile(int ix, int iz);
        TileSim& ensureTileAtWorld(float wx, float wy);
        int buildTerrainFromEnv(); // returns # loaded tiles

        // Physics / AOI surface
        void addCapsule(uint32_t eid, const RF::Transform& t);
        void removeBody(uint32_t eid);
        btRigidBody* findBody(uint32_t eid);
        btDynamicsWorld* worldForEid(uint32_t eid);
        TileSim* tileOfEid(uint32_t eid);

        void aoiOnSpawn(uint32_t eid, float px, float py);
        void aoiOnDespawn(uint32_t eid);
        void aoiMove(uint32_t eid, float px, float py);
        void queryAOI(float cx, float cy, float radius, uint32_t maxOut, std::vector<uint32_t>& out) const;
        void forEachTile(const std::function<void(TileSim&)>& fn) const;

        float cellMeters() const { return grid_.Cell; }
        float haloMeters() const { return grid_.Halo; }
        SimGrid        grid_;
 private:
     void initTileWorld(TileSim&);
    
     AoiGrid        aoi_;
     TerrainService terrain_;
    };

} // namespace rshard
