#pragma once
#include <cstdint>
#include <vector>
#include <optional>
#include <memory>
#include <functional>
#include <unordered_map>
#include "include/RiftShared/PhysicsWorld.hpp"
#include "include/RiftState/RiftState.hpp"          // RF::RiftState, RF::Transform, RF::EntityID
#include "src/core/common_types/common_types.hpp"   // ::RiftHandler::Shared::Vec3
#include "include/RiftShared/Math.hpp"

using namespace RF;

namespace RiftWorld {

    using RF::Vec3;
    using RF::EntityID;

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

    struct HeightfieldDesc {
        int   width{ 0 };
        int   height{ 0 };
        float scaleXZ{ 1.0f };
        float scaleY{ 1.0f };
        std::vector<float> samples;
    };

    struct TriMeshDesc {
        std::vector<Vec3>    vertices;
        std::vector<uint32_t> indices;
        Pose pose{};
    };

    struct BoxDesc { Vec3 halfExtents{ 0.5f,0.5f,0.5f }; };
    struct SphereDesc { float radius{ 0.5f }; };
    struct CapsuleDesc { float radius{ 0.25f }; float halfHeight{ 0.5f }; };
    struct CylinderDesc { float radius{ 0.5f };  float halfHeight{ 0.5f }; };

    struct Material {
        float friction{ 0.8f };
        float restitution{ 0.0f };
    };

    struct Body {
        float mass{ 0.0f };
        Vec3  linearVel{ 0,0,0 };
        Vec3  angularVel{ 0,0,0 };
        std::optional<EntityID> eid;
    };

    struct ChunkKey { int cx{ 0 }; int cy{ 0 }; };

    struct ShapeInfo {
        ShapeId     id{ kInvalidShape };
        ShapeKind   kind{ ShapeKind::Box };
        bool        dynamic{ false };
        std::optional<EntityID> eid;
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

        virtual ShapeInfo AddHeightfieldTile(const ChunkKey& key,
            const HeightfieldDesc& hf,
            const Pose& pose,
            const Material& mat) = 0;

        virtual ShapeInfo AddTriMeshBVH(const ChunkKey& key,
            const TriMeshDesc& mesh,
            const Material& mat) = 0;

        virtual ShapeInfo AddBox(const ChunkKey& key, const BoxDesc& box, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddSphere(const ChunkKey& key, const SphereDesc& sph, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddCapsule(const ChunkKey& key, const CapsuleDesc& cap, const Pose& pose,
            const Material& mat, const Body& body) = 0;
        virtual ShapeInfo AddCylinder(const ChunkKey& key, const CylinderDesc& cyl, const Pose& pose,
            const Material& mat, const Body& body) = 0;

        virtual bool RemoveShape(ShapeId id) = 0;
        virtual void RemoveChunk(const ChunkKey& key) = 0;

        virtual RayHit RaycastFirst(const Vec3& from, const Vec3& dir, float range,
            std::optional<uint32_t> ignoreEid = std::nullopt,
            bool dynamicOnly = false) const = 0;

        virtual std::optional<float> SampleHeightApprox(const Vec3& worldXY,
            float maxDrop = 2000.0f) const = 0;
        virtual void QueryAABB(const Vec3& min, const Vec3& max,
            std::vector<ShapeId>& out) const = 0;

        virtual bool SetVelocity(EntityID eid, const Vec3& v) = 0;
        virtual bool ApplyImpulse(EntityID eid, const Vec3& impulse) = 0;

        virtual RF::RiftState& state() = 0;
        virtual RiftPhysRust::World& phys() = 0;
    };

    std::unique_ptr<IRiftWorld> Create(RF::RiftState& state, RiftPhysRust::World& phys);

} // namespace RiftWorld
