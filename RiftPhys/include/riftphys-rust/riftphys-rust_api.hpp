// riftphys-rust_api.hpp
#pragma once

#include <cstdint>
#include "riftphys_c.h"

namespace RiftPhysRust
{
    class World
    {
    public:
        World(std::uint32_t maxBodies, std::uint32_t maxColliders);
        ~World();

        World(const World&) = delete;
        World& operator=(const World&) = delete;

        World(World&& other) noexcept;
        World& operator=(World&& other) noexcept;

        bool IsValid() const { return m_world != nullptr; }

        void SetEpoch(std::uint64_t epoch);
        void SetRngSeed(std::uint64_t seed);
        void Step(float dt);

        std::uint32_t AddCapsule(const RPhysCapsuleBodyDesc& desc);
        std::uint32_t AddBox(const RPhysBoxBodyDesc& desc);
        std::uint32_t AddSphere(const RPhysSphereBodyDesc& desc);
        bool          RemoveBody(std::uint32_t bodyId);

        bool GetPose(std::uint32_t bodyId, RPhysIsometry& outPose) const;
        bool SetPose(std::uint32_t bodyId, const RPhysIsometry& pose);
        bool GetVelocity(std::uint32_t bodyId, RPhysVelocity& outVel) const;
        bool SetVelocity(std::uint32_t bodyId, const RPhysVelocity& vel);
        bool ApplyImpulse(std::uint32_t bodyId, const RPhysVec3& impulse);

        bool Raycast(const RPhysRayQuery& query, RPhysRayHit& outHit) const;
        bool CapsuleSweep(const RPhysCapsuleSweepQuery& query, RPhysCapsuleSweepHit& outHit) const;

        RPhysWorld* Raw() { return m_world; }
        const RPhysWorld* Raw() const { return m_world; }

    private:
        RPhysWorld* m_world = nullptr;
    };

    inline RPhysVec3 MakeVec3(float x, float y, float z)
    {
        RPhysVec3 v{ x, y, z };
        return v;
    }

    inline RPhysQuat MakeQuat(float x, float y, float z, float w)
    {
        RPhysQuat q{ x, y, z, w };
        return q;
    }
} // namespace RiftPhysRust
