// IRiftPhysics.hpp
#pragma once

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Physics/RiftMaterials.hpp"

#include <memory>
#include <cstdint>
#include <vector>

namespace RF::Physics {
    using EID = RF::EntityID;

    inline bool operator<(EID a, EID b) noexcept { return a.v < b.v; }

    struct Pose { float x{}, y{}, z{}, yaw{}; };
    struct Velocity { float vx{}, vy{}, vz{}; };
    struct SyncState { EID eid; Pose pose; };

    struct ContactEvent {
        EID a; EID b;
        uint16_t contactIndex;
        float nx, ny, nz, impulse;
        float lx, ly, lz;
    };

    struct RaycastHit {
        EID hit;
        float t;
        float hx, hy, hz, nx, ny, nz;
    };

    enum class Phase : uint8_t { Build, Simulate, Query, Sync };

    enum class HeightSampleType : uint8_t {
        U16,
        F32
    };

    struct HeightfieldInfo {
        HeightSampleType type;
        const void* data;

        // Grid dimensions in samples
        int width;  // Maps to 'cs' (chunk samples) in terrain logic
        int height; // Maps to 'cs' (chunk samples) in terrain logic

        // Metric scaling (Canonical X/Z spacing)
        float metersPerSampleX;
        float metersPerSampleZ;
        float metersPerSampleY; // Vertical scaling (usually 1.0f)

        // Height domain
        float minHeight;
        float maxHeight;
        float heightScale; // Used for U16 -> meters

        // Bullet / Backend hints
        int upAxis;         // 1 for Y-Up
        bool flipQuadEdges; // Diamond subdivision
    };

    class IRiftPhysics {
    public:
        virtual ~IRiftPhysics() = default;
        virtual void begin_build() = 0;
        virtual void end_build() = 0;
        virtual void step_fixed() = 0;
        virtual void begin_query() = 0;
        virtual void end_query() = 0;
        virtual std::vector<SyncState> sync_to_state() = 0;
        virtual void create_dynamic(EID eid, const Pose& pose, float mass) = 0;
        virtual void destroy(EID eid) = 0;
        virtual Velocity get_linear_velocity(EID eid) = 0;
        virtual void set_linear_velocity(EID eid, const Velocity& v) = 0;

        // [UPDATED] Added mask parameter
        virtual bool raycast(
            float ox, float oy, float oz,
            float dx, float dy, float dz,
            float maxDist,
            RaycastHit& outHit,
            EID ignore = RF::kInvalidEID,
            uint32_t mask = 0xFFFFFFFF
        ) = 0;

        virtual void consume_contacts(std::vector<ContactEvent>& out) = 0;
        virtual void create_heightfield(EID eid, const HeightfieldInfo& info, const RF::Vec3& centerW, MaterialId material = MaterialId::Terrain) = 0;
        virtual void* get_raw_body(uint32_t eid_v) = 0;
        virtual void rebase_world(const RF::Vec3& delta) = 0;

        // [UPDATED] Added mask parameter
        virtual bool capsule_cast(
            const RF::Vec3& from,
            const RF::Vec3& to,
            float radius,
            float halfHeight,
            EID ignore,
            RaycastHit& outHit,
            uint32_t mask = 0xFFFFFFFF
        ) = 0;
    };

    std::unique_ptr<IRiftPhysics> MakeBulletPhysics();
} // namespace RF::Physics