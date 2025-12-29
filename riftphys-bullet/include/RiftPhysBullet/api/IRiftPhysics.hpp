// ============================================================================
// File: riftphys-bullet/include/api/IRiftPhysics.hpp
// Canonical World Contract (RiftPhys):
//   - Left-Handed (LH)
//   - Y-up (up axis = +Y, index 1)
//   - Ground plane = X/Z
//   - Yaw rotates about +Y (radians)
//     yaw=0 aligns local +X with world +X
//     +yaw rotates local +X toward world +Z (LH)
//   - All query inputs/outputs are in canonical world coords.
// ============================================================================

#pragma once

#include <cstdint>
#include <vector>
#include <memory>
#include <type_traits>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"

namespace RiftPhys {

    namespace WC = RF::Shared::Physics::WorldCoords;

    using EID = RF::EntityID;
    inline constexpr EID kInvalidEid = RF::kInvalidEID;

    static_assert(std::is_same_v<std::underlying_type_t<WC::Axis>, std::uint8_t>, "Axis must be u8.");
    static_assert(WC::kHandedness == WC::Handedness::Left, "IRiftPhysics requires LH canonical world.");
    static_assert(WC::kUpAxisIndex == 1, "IRiftPhysics requires Y-up canonical world (AxisIndex=1).");

    // Canonical pose: position in meters, yaw in radians about +Y (WC::kUpAxis).
    // yaw=0 aligns local +X with world +X; +yaw rotates local +X toward world +Z (LH).
    struct Pose {
        float px{}, py{}, pz{};
        float yaw{};
    };

    static_assert(std::is_standard_layout_v<Pose>&& std::is_trivially_copyable_v<Pose>, "Pose must be POD.");
    static_assert(sizeof(Pose) == 16, "Pose must remain 16 bytes (4 floats).");

    enum class ShapeKind : std::uint8_t { Box, Sphere, Capsule, Heightfield };

    struct PhysMaterial {
        float friction{ 0.6f };
        float restitution{ 0.0f };
    };

    struct ShapeDesc {
        ShapeKind kind{ ShapeKind::Sphere };

        // Box: half extents (x,y,z) in meters
        // Sphere: radius in x (meters)
        // Capsule (Y-aligned): radius = x (meters), cylinderHeight = y (meters), excludes hemispheres
        float x{ 0 }, y{ 0 }, z{ 0 };

        PhysMaterial mat{};
    };

    struct RigidBodyDesc {
        bool  dynamic{ true };
        float mass{ 1.0f };   // kg
        bool  ccd{ false };
        bool  kinematic{ false };
        ShapeDesc shape{};
    };

    // NOTE: Bullet heightfields support PHY_FLOAT and PHY_SHORT (signed 16-bit).
    // If you truly have unsigned 16-bit samples, convert/bias before passing, or use F32.
    enum class HeightSampleType : std::uint8_t { S16, F32 };

    // Heightfield contract (canonical world, Y-up):
    // - grid spans world X/Z
    // - height is along world +Y
    // - sample indexing is row-major: sample(x,z) = data[z * width + x]
    // - metersPerSampleX/Z define spacing along X/Z
    // - minHeight/maxHeight are in meters (world Y)
    struct HeightfieldInfo {
        int width{ 0 };   // samples along world X
        int height{ 0 };  // samples along world Z (grid depth)

        HeightSampleType type{ HeightSampleType::F32 };
        const void* data{ nullptr }; // must outlive the shape

        float metersPerSampleX{ 1.0f };
        float metersPerSampleZ{ 1.0f };
        float metersPerSampleY{ 1.0f };

        float minHeight{ 0.0f };   // world Y
        float maxHeight{ 100.0f }; // world Y

        int   upAxis{ static_cast<int>(WC::kUpAxisIndex) }; // must remain Y-up (1)

        // Bullet uses this as "heightScale" only for S16; for F32 this is typically 1.0.
        float heightScale{ 1.0f };

        bool  flipQuadEdges{ false };
        PhysMaterial mat{};
    };

    static_assert(sizeof(int) == 4, "IRiftPhysics assumes 32-bit int for heightfield dims.");

    struct RayHit {
        EID eid{ kInvalidEid };
        float px{}, py{}, pz{};
        float nx{}, ny{}, nz{};
        float t{}; // fraction along ray [0,1]
    };

    struct SweepHit {
        EID eid{ kInvalidEid };
        float px{}, py{}, pz{};
        float nx{}, ny{}, nz{};
        float t{}; // fraction along sweep [0,1]
        bool startedOverlapping{ false };
    };

    struct ContactPair { EID a{ kInvalidEid }, b{ kInvalidEid }; };

    class IRiftPhysics {
    public:
        virtual ~IRiftPhysics() = default;

        virtual void init() = 0;
        virtual void shutdown() = 0;

        virtual EID create_static(EID eid, const ShapeDesc&, const Pose&) = 0;
        virtual EID create_heightfield(EID eid, const HeightfieldInfo&, const Pose&) = 0;
        virtual EID create_body(EID eid, const RigidBodyDesc&, const Pose&) = 0;

        virtual void destroy(EID eid) = 0;

        virtual void step(float dt) = 0;

        // shift_origin(+delta) means: translate all physics objects by -delta.
        virtual void shift_origin(float dx, float dy, float dz) = 0;

        virtual void set_velocity(EID eid, float vx, float vy, float vz) = 0;
        virtual void set_pose_kinematic(EID eid, const Pose&) = 0;
        virtual bool get_pose(EID eid, Pose& out) const = 0;

        // Queries (canonical world coords, LH + Y-up)
        virtual bool raycast(const float* o3, const float* d3_unit, float maxT,
            EID ignoreEid, RayHit& out) = 0;

        // Capsule is Y-aligned in canonical world. "height" is cylinder height (excludes hemispheres).
        virtual bool sweep_capsule(float radius, float height,
            const Pose& from, const Pose& to,
            EID ignoreEid,
            SweepHit& out) = 0;

        virtual void fetch_contacts(std::vector<ContactPair>& out) = 0;
    };

    std::unique_ptr<IRiftPhysics> CreateBulletPhysics();

} // namespace RiftPhys
