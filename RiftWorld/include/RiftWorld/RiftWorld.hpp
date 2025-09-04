#pragma once
#include <cstdint>
#include <vector>
#include <optional>
#include <memory>
#include <functional>
#include <unordered_map>

#include "include/RiftState/RiftState.hpp"                          // RF::RiftState, RF::Transform, RF::EntityID
#include "RiftPhys/RiftPhysAPI.hpp"               // RFPhys::World
#include "src/core/common_types/common_types.hpp" // ::RiftHandler::Shared::Vec3

// ----------------------------- Overview -----------------------------
// RiftWorld is for server-side terrain + collider generation/streaming.
// - Create heightfield tiles from samples
// - Bake static meshes (triangle soup) into BVH shapes
// - Spawn static/dynamic primitives (box, capsule, cylinder, sphere)
// - Optional: create a backing RF::Entity for dynamic bodies (so abilities/logic can find them)
// - Helpers: sample height (by data or ray), down-raycast, AABB queries
// - Chunk-aware: (cx, cy) keyed streaming hooks (you implement loading rules/persistence)
// --------------------------------------------------------------------

namespace RiftWorld {

    using Vec3 = ::RiftHandler::Shared::Vec3;

    struct Euler {
        float pitch{ 0 }, yaw{ 0 }, roll{ 0 }; // radians, Z-up convention for yaw
    };

    struct Pose {
        Vec3  p{ 0,0,0 };
        Euler r{};
    };

    enum class ShapeKind : uint8_t {
        TerrainHF = 1,
        TriMeshBVH = 2,
        Box = 3,
        Sphere = 4,
        Capsule = 5,
        Cylinder = 6,
        Compound = 7
    };

    using ShapeId = uint32_t;
    static constexpr ShapeId kInvalidShape = 0;

    // Heightfield description (supply normalized or real-height samples as floats)
    struct HeightfieldDesc {
        int   width{ 0 };
        int   height{ 0 };
        float scaleXZ{ 1.0f };   // meters per texel on X/Y
        float scaleY{ 1.0f };   // meters per sample in Z (height scale)
        // Row-major float samples, size = width*height
        std::vector<float> samples;
    };

    // Simple triangle soup (static geometry)
    struct TriMeshDesc {
        std::vector<Vec3>   vertices;  // world or local space (applied with pose)
        std::vector<uint32_t> indices; // 3*i..3*i+2 forming triangles
        Pose pose{};                   // where to bake it
    };

    // Prototype for primitive shapes
    struct BoxDesc { Vec3 halfExtents{ 0.5f,0.5f,0.5f }; };
    struct SphereDesc { float radius{ 0.5f }; };
    struct CapsuleDesc { float radius{ 0.25f }; float halfHeight{ 0.5f }; /* Z axis */ };
    struct CylinderDesc { float radius{ 0.5f };  float halfHeight{ 0.5f }; /* Z axis */ };

    // Physical material props
    struct Material {
        float friction{ 0.8f };
        float restitution{ 0.0f };
    };

    // Rigid body params (mass=0 => static)
    struct Body {
        float mass{ 0.0f };
        Vec3  linearVel{ 0,0,0 };
        Vec3  angularVel{ 0,0,0 };
        // Optional: tag with an existing or new EntityID in state (dynamic recommended)
        std::optional<RF::EntityID> eid;
    };

    // Streaming key (tile/chunk id). Choose your cell size externally (e.g., 1km)
    struct ChunkKey { int cx{ 0 }; int cy{ 0 }; };

    struct ShapeInfo {
        ShapeId     id{ kInvalidShape };
        ShapeKind   kind{ ShapeKind::Box };
        bool        dynamic{ false };
        std::optional<RF::EntityID> eid; // present for dynamic bodies if requested
    };

    struct RayHit {
        bool  hit{ false };
        Vec3  point{ 0,0,0 };
        Vec3  normal{ 0,0,1 };
        float fraction{ 1.0f };
        ShapeId shape{ kInvalidShape };
        std::optional<uint32_t> eid;
    };

    class IRiftWorld {
    public:
        virtual ~IRiftWorld() = default;

        // ------- Terrain & Static --------
        virtual ShapeInfo AddHeightfieldTile(const ChunkKey& key,
            const HeightfieldDesc& hf,
            const Pose& pose,
            const Material& mat) = 0;

        virtual ShapeInfo AddTriMeshBVH(const ChunkKey& key,
            const TriMeshDesc& mesh,
            const Material& mat) = 0;

        // ------- Primitives (static or dynamic) -------
        virtual ShapeInfo AddBox(const ChunkKey& key, const BoxDesc& box, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddSphere(const ChunkKey& key, const SphereDesc& sph, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddCapsule(const ChunkKey& key, const CapsuleDesc& cap, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddCylinder(const ChunkKey& key, const CylinderDesc& cyl, const Pose& pose,
            const Material& mat, const Body& body) = 0;

        // ------- Lifecycle -------
        virtual bool RemoveShape(ShapeId id) = 0;
        virtual void RemoveChunk(const ChunkKey& key) = 0;

        // ------- Queries & helpers -------
        // Returns first (closest) hit against anything; dir normalized internally.
        virtual RayHit RaycastFirst(const Vec3& from, const Vec3& dir, float range,
            std::optional<uint32_t> ignoreEid = std::nullopt,
            bool dynamicOnly = false) const = 0;

        // Sample height by data if known; otherwise down-ray into physics.
        virtual std::optional<float> SampleHeightApprox(const Vec3& worldXY, float maxDrop = 2000.0f) const = 0;

        // AABB query (coarse); returns ShapeIds overlapped.
        virtual void QueryAABB(const Vec3& min, const Vec3& max, std::vector<ShapeId>& out) const = 0;

        // Utilities
        virtual bool SetVelocity(RF::EntityID eid, const Vec3& v) = 0;            // dynamic only
        virtual bool ApplyImpulse(RF::EntityID eid, const Vec3& impulse) = 0;     // dynamic only

        // Accessors
        virtual RF::RiftState& state() = 0;
        virtual RFPhys::World& phys() = 0;
    };

    // Factory
    std::unique_ptr<IRiftWorld> Create(RF::RiftState& state, RFPhys::World& phys);

} // namespace RiftWorld
