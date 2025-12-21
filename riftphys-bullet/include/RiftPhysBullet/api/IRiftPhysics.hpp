// File: riftphys-bullet/include/api/IRiftPhysics.hpp
#pragma once
#include <cstdint>
#include <vector>
#include <memory>

namespace RiftPhys {

    // Canonical, yaw-only pose (Z-up).
    struct Pose { float px, py, pz; float yaw; };

    enum class ShapeKind : std::uint8_t { Box, Sphere, Capsule, Heightfield };

    struct PhysMaterial {
        float friction{ 0.6f };
        float restitution{ 0.0f };
    };

    struct ShapeDesc {
        ShapeKind kind{ ShapeKind::Sphere };
        // Box: half extents (x,y,z)
        // Sphere: radius in x
        // Capsule: radius=x, cylinderHeight=y (no hemispheres)
        float x{ 0 }, y{ 0 }, z{ 0 };
        PhysMaterial mat{};
    };

    struct RigidBodyDesc {
        bool  dynamic{ true };
        float mass{ 1.0f };
        bool  ccd{ false };
        bool  kinematic{ false };
        ShapeDesc shape{};
    };

    enum class HeightSampleType : std::uint8_t { U16, F32 };

    // Heightfield is special because it references raw sample memory.
    // Contract: hf.data must outlive the physics shape.
    struct HeightfieldInfo {
        int width{ 0 };   // samples X
        int height{ 0 };  // samples Y
        HeightSampleType type{ HeightSampleType::F32 };
        const void* data{ nullptr };

        float metersPerSampleX{ 1.0f };
        float metersPerSampleY{ 1.0f };

        float minHeight{ 0.0f };
        float maxHeight{ 100.0f };

        int   upAxis{ 2 };          // Z-up
        float heightScale{ 1.0f };  // only used if U16
        bool  flipQuadEdges{ false };
        PhysMaterial mat{};
    };

    struct RayHit {
        std::uint32_t eid{ 0 };
        float px{}, py{}, pz{};
        float nx{}, ny{}, nz{};
        float t{}; // fraction along ray [0,1]
    };

    struct SweepHit {
        std::uint32_t eid{ 0 };
        float px{}, py{}, pz{};
        float nx{}, ny{}, nz{};
        float t{}; // fraction along sweep [0,1]
        bool startedOverlapping{ false };
    };

    struct ContactPair { std::uint32_t a{ 0 }, b{ 0 }; };

    class IRiftPhysics {
    public:
        virtual ~IRiftPhysics() = default;

        virtual void init() = 0;
        virtual void shutdown() = 0;

        // EID is the handle. Return value is convenience (return eid on success, 0 on failure).
        virtual std::uint32_t create_static(std::uint32_t eid, const ShapeDesc&, const Pose&) = 0;
        virtual std::uint32_t create_heightfield(std::uint32_t eid, const HeightfieldInfo&, const Pose&) = 0;
        virtual std::uint32_t create_body(std::uint32_t eid, const RigidBodyDesc&, const Pose&) = 0;

        virtual void destroy(std::uint32_t eid) = 0;

        // Fixed step only.
        virtual void step(float dt) = 0;
        
        // Rebase world origin by +delta.
        // Contract: implementation translates all physics objects by -delta (so coordinates stay small).
        virtual void shift_origin(float dx, float dy, float dz) = 0;
        
        virtual void set_velocity(std::uint32_t eid, float vx, float vy, float vz) = 0;
        virtual void set_pose_kinematic(std::uint32_t eid, const Pose&) = 0;
        virtual bool get_pose(std::uint32_t eid, Pose& out) const = 0;

        // Queries (EID-aware)
        virtual bool raycast(const float* o3, const float* d3_unit, float maxT, std::uint32_t ignoreEid, RayHit& out) = 0;

        virtual bool sweep_capsule(float radius, float height,
            const Pose& from, const Pose& to,
            std::uint32_t ignoreEid,
            SweepHit& out) = 0;

        virtual void fetch_contacts(std::vector<ContactPair>& out) = 0;
    };

    // Factory: returns Bullet-backed implementation without exposing Bullet in this header.
    std::unique_ptr<IRiftPhysics> CreateBulletPhysics();

} // namespace RiftPhys
