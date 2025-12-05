// RiftWorld.cpp
#include "pch.h"
#include "../../include/RiftWorld/RiftWorld.hpp"
#include "include/RiftShared/PhysicsWorld.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <limits>

namespace RiftWorld {

    using RF::EntityID;
    using RF::Vec3;

    // ----------------- helpers -----------------

    static inline std::int64_t chunk_hash(int cx, int cy) {
        return (static_cast<std::int64_t>(cx) << 32) ^
            static_cast<std::uint32_t>(cy);
    }

    static inline float sqr(float v) { return v * v; }

    // ----------------- internal storage -----------------

    struct StoredShape {
        ShapeId     id{ kInvalidShape };
        ShapeKind   kind{ ShapeKind::Box };
        bool        dynamic{ false };
        ChunkKey    key{};
        std::optional<EntityID> eid;

        // One of these will be meaningful depending on kind:
        HeightfieldDesc hf;
        TriMeshDesc     mesh;
        BoxDesc         box;
        SphereDesc      sphere;
        CapsuleDesc     capsule;
        CylinderDesc    cyl;
        Pose            pose{};
    };

    class WorldImpl final : public IRiftWorld {
    public:
        WorldImpl(RF::RiftState& state, RiftPhysRust::World& phys)
            : state_(state), phys_(phys) {
        }

        // -------- terrain / static geometry --------

        ShapeInfo AddHeightfieldTile(const ChunkKey& key,
            const HeightfieldDesc& hf,
            const Pose& pose,
            const Material&) override
        {
            if (hf.width <= 1 || hf.height <= 1 ||
                hf.samples.size() != static_cast<size_t>(hf.width * hf.height)) {
                return {};
            }

            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::TerrainHF;
            s.dynamic = false;
            s.key = key;
            s.hf = hf;
            s.pose = pose;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, std::nullopt };
        }

        ShapeInfo AddTriMeshBVH(const ChunkKey& key,
            const TriMeshDesc& mesh,
            const Material&) override
        {
            if (mesh.indices.size() < 3 || mesh.vertices.empty()) {
                return {};
            }

            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::TriMeshBVH;
            s.dynamic = false;
            s.key = key;
            s.mesh = mesh;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, std::nullopt };
        }

        // -------- primitive shapes --------

        ShapeInfo AddBox(const ChunkKey& key, const BoxDesc& box, const Pose& pose,
            const Material&, const Body& body) override
        {
            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::Box;
            s.dynamic = (body.mass > 0.0f);
            s.key = key;
            s.box = box;
            s.pose = pose;
            s.eid = body.eid;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, s.eid };
        }

        ShapeInfo AddSphere(const ChunkKey& key, const SphereDesc& sph, const Pose& pose,
            const Material&, const Body& body) override
        {
            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::Sphere;
            s.dynamic = (body.mass > 0.0f);
            s.key = key;
            s.sphere = sph;
            s.pose = pose;
            s.eid = body.eid;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, s.eid };
        }

        ShapeInfo AddCapsule(const ChunkKey& key, const CapsuleDesc& cap, const Pose& pose,
            const Material&, const Body& body) override
        {
            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::Capsule;
            s.dynamic = (body.mass > 0.0f);
            s.key = key;
            s.capsule = cap;
            s.pose = pose;
            s.eid = body.eid;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, s.eid };
        }

        ShapeInfo AddCylinder(const ChunkKey& key, const CylinderDesc& cyl, const Pose& pose,
            const Material&, const Body& body) override
        {
            StoredShape s{};
            s.id = nextId_++;
            s.kind = ShapeKind::Cylinder;
            s.dynamic = (body.mass > 0.0f);
            s.key = key;
            s.cyl = cyl;
            s.pose = pose;
            s.eid = body.eid;

            shapes_.emplace(s.id, s);
            chunkIndex_.emplace(chunk_hash(key.cx, key.cy), s.id);

            return { s.id, s.kind, s.dynamic, s.eid };
        }

        // -------- lifecycle --------

        bool RemoveShape(ShapeId id) override {
            auto it = shapes_.find(id);
            if (it == shapes_.end()) return false;

            auto key = it->second.key;
            auto h = chunk_hash(key.cx, key.cy);

            auto range = chunkIndex_.equal_range(h);
            for (auto p = range.first; p != range.second; ) {
                if (p->second == id) p = chunkIndex_.erase(p);
                else ++p;
            }

            shapes_.erase(it);
            return true;
        }

        void RemoveChunk(const ChunkKey& key) override {
            auto h = chunk_hash(key.cx, key.cy);
            auto range = chunkIndex_.equal_range(h);

            std::vector<ShapeId> toRemove;
            for (auto p = range.first; p != range.second; ++p) {
                toRemove.push_back(p->second);
            }
            for (auto sid : toRemove) {
                RemoveShape(sid);
            }
        }

        // -------- queries / helpers --------

        RayHit RaycastFirst(const Vec3& from, const Vec3& dir, float range,
            std::optional<uint32_t>,
            bool) const override
        {
            RayHit out{};
            const float len2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
            if (len2 < 1e-8f || range <= 0.0f) return out;

            // Only support "down" rays via heightfields for now.
            Vec3 dNorm = dir;
            const float inv = 1.0f / std::sqrt(len2);
            dNorm.x *= inv; dNorm.y *= inv; dNorm.z *= inv;

            const bool approxDown = (dNorm.z < -0.5f);
            if (!approxDown) return out;

            // Project to XY and use SampleHeightApprox
            Vec3 xy{ from.x, from.y, 0.0f };
            auto hOpt = SampleHeightApprox(xy, range);
            if (!hOpt) return out;

            float hitZ = *hOpt;
            float dz = from.z - hitZ;
            if (dz < 0.0f || dz > range) return out;

            out.hit = true;
            out.point = { from.x, from.y, hitZ };
            out.normal = { 0.0f, 0.0f, 1.0f };
            out.fraction = dz / range;
            out.shape = kInvalidShape; // you can fill this later if you want HF ids
            out.eid = std::nullopt;
            return out;
        }

        std::optional<float> SampleHeightApprox(const Vec3& worldXY,
            float) const override
        {
            // For now: brute force over all heightfields, compute height in local tile space,
            // pick the one where XY is in tile bounds with smallest height.
            float bestZ = std::numeric_limits<float>::max();
            bool  found = false;

            for (const auto& kv : shapes_) {
                const auto& s = kv.second;
                if (s.kind != ShapeKind::TerrainHF) continue;

                const auto& hf = s.hf;
                const auto& pose = s.pose;

                // We assume pose.r is small / zero for terrain tiles; ignore rotation for now.
                float localX = (worldXY.x - pose.p.x) / hf.scaleXZ;
                float localY = (worldXY.y - pose.p.y) / hf.scaleXZ;

                if (localX < 0.0f || localY < 0.0f ||
                    localX > float(hf.width - 1) ||
                    localY > float(hf.height - 1)) {
                    continue;
                }

                int x0 = int(std::floor(localX));
                int y0 = int(std::floor(localY));
                int x1 = std::min(x0 + 1, hf.width - 1);
                int y1 = std::min(y0 + 1, hf.height - 1);

                float tx = localX - float(x0);
                float ty = localY - float(y0);

                auto idx = [&](int x, int y) {
                    return y * hf.width + x;
                    };

                float h00 = hf.samples[idx(x0, y0)];
                float h10 = hf.samples[idx(x1, y0)];
                float h01 = hf.samples[idx(x0, y1)];
                float h11 = hf.samples[idx(x1, y1)];

                float h0 = h00 + (h10 - h00) * tx;
                float h1 = h01 + (h11 - h01) * tx;
                float h = h0 + (h1 - h0) * ty;

                float worldZ = pose.p.z + h * hf.scaleY;
                if (worldZ < bestZ) {
                    bestZ = worldZ;
                    found = true;
                }
            }

            if (!found) return std::nullopt;
            return bestZ;
        }

        void QueryAABB(const Vec3& min, const Vec3& max,
            std::vector<ShapeId>& out) const override
        {
            for (const auto& kv : shapes_) {
                const auto& s = kv.second;

                Vec3 sMin{}, sMax{};
                if (!computeShapeAABB(s, sMin, sMax)) continue;

                bool overlap =
                    (sMin.x <= max.x && sMax.x >= min.x) &&
                    (sMin.y <= max.y && sMax.y >= min.y) &&
                    (sMin.z <= max.z && sMax.z >= min.z);

                if (overlap) out.push_back(s.id);
            }
        }

        bool SetVelocity(EntityID, const Vec3&) override {
            // Not wired to RiftPhys-rust yet; this is where you later map eid -> bodyId
            // and call phys_.SetVelocity(...) once that mapping exists.
            return false;
        }

        bool ApplyImpulse(EntityID, const Vec3&) override {
            // Same story: wire eid -> bodyId and call phys_.ApplyImpulse(...) later.
            return false;
        }

        RF::RiftState& state() override { return state_; }
        RiftPhysRust::World& phys()  override { return phys_; }

    private:
        static bool computeShapeAABB(const StoredShape& s, Vec3& outMin, Vec3& outMax) {
            const Pose& pose = s.pose;
            switch (s.kind) {
            case ShapeKind::TerrainHF: {
                const auto& hf = s.hf;
                if (hf.width <= 0 || hf.height <= 0 || hf.samples.empty()) return false;

                float minH = hf.samples[0];
                float maxH = hf.samples[0];
                for (float v : hf.samples) {
                    minH = std::min(minH, v);
                    maxH = std::max(maxH, v);
                }

                float sx = hf.scaleXZ * float(hf.width);
                float sy = hf.scaleXZ * float(hf.height);

                outMin.x = pose.p.x;
                outMin.y = pose.p.y;
                outMin.z = pose.p.z + minH * hf.scaleY;

                outMax.x = pose.p.x + sx;
                outMax.y = pose.p.y + sy;
                outMax.z = pose.p.z + maxH * hf.scaleY;
                return true;
            }
            case ShapeKind::Box: {
                const auto& h = s.box.halfExtents;
                outMin = { pose.p.x - h.x, pose.p.y - h.y, pose.p.z - h.z };
                outMax = { pose.p.x + h.x, pose.p.y + h.y, pose.p.z + h.z };
                return true;
            }
            case ShapeKind::Sphere: {
                float r = s.sphere.radius;
                outMin = { pose.p.x - r, pose.p.y - r, pose.p.z - r };
                outMax = { pose.p.x + r, pose.p.y + r, pose.p.z + r };
                return true;
            }
            case ShapeKind::Capsule:
            case ShapeKind::Cylinder: {
                float r = (s.kind == ShapeKind::Capsule) ? s.capsule.radius : s.cyl.radius;
                float hh = (s.kind == ShapeKind::Capsule) ? s.capsule.halfHeight : s.cyl.halfHeight;
                outMin = { pose.p.x - r, pose.p.y - r, pose.p.z - hh - r };
                outMax = { pose.p.x + r, pose.p.y + r, pose.p.z + hh + r };
                return true;
            }
            case ShapeKind::TriMeshBVH: {
                if (s.mesh.vertices.empty()) return false;
                float minx = s.mesh.vertices[0].x;
                float miny = s.mesh.vertices[0].y;
                float minz = s.mesh.vertices[0].z;
                float maxx = minx, maxy = miny, maxz = minz;
                for (const auto& v : s.mesh.vertices) {
                    minx = std::min(minx, v.x);
                    miny = std::min(miny, v.y);
                    minz = std::min(minz, v.z);
                    maxx = std::max(maxx, v.x);
                    maxy = std::max(maxy, v.y);
                    maxz = std::max(maxz, v.z);
                }
                outMin = { minx + s.mesh.pose.p.x,
                           miny + s.mesh.pose.p.y,
                           minz + s.mesh.pose.p.z };
                outMax = { maxx + s.mesh.pose.p.x,
                           maxy + s.mesh.pose.p.y,
                           maxz + s.mesh.pose.p.z };
                return true;
            }
            default:
                return false;
            }
        }

    private:
        RF::RiftState& state_;
        RiftPhysRust::World& phys_;
        ShapeId nextId_{ 1 };

        std::unordered_map<ShapeId, StoredShape> shapes_;
        std::unordered_multimap<std::int64_t, ShapeId> chunkIndex_;
    };

    std::unique_ptr<IRiftWorld> Create(RF::RiftState& state, RiftPhysRust::World& phys) {
        return std::make_unique<WorldImpl>(state,   phys);
    }

} // namespace RiftWorld
