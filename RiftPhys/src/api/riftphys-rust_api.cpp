// riftphys-rust_api.cpp
#include "pch.h"
#include "../../Include/riftphys-rust/riftphys-rust_api.hpp"
namespace RiftPhysRust
{
    World::World(std::uint32_t maxBodies, std::uint32_t maxColliders)
    {
        m_world = rphys_world_create(maxBodies, maxColliders);
    }

    World::~World()
    {
        if (m_world)
        {
            rphys_world_destroy(m_world);
            m_world = nullptr;
        }
    }

    World::World(World&& other) noexcept
        : m_world(other.m_world)
    {
        other.m_world = nullptr;
    }

    World& World::operator=(World&& other) noexcept
    {
        if (this != &other)
        {
            if (m_world)
            {
                rphys_world_destroy(m_world);
            }
            m_world = other.m_world;
            other.m_world = nullptr;
        }
        return *this;
    }

    void World::SetEpoch(std::uint64_t epoch)
    {
        if (m_world)
        {
            rphys_world_set_epoch(m_world, epoch);
        }
    }

    void World::SetRngSeed(std::uint64_t seed)
    {
        if (m_world)
        {
            rphys_world_set_rng_seed(m_world, seed);
        }
    }

    void World::Step(float dt)
    {
        if (m_world)
        {
            rphys_world_step(m_world, dt);
        }
    }

    std::uint32_t World::AddCapsule(const RPhysCapsuleBodyDesc& desc)
    {
        if (!m_world) return 0;
        return rphys_add_capsule_body(m_world, &desc);
    }

    std::uint32_t World::AddBox(const RPhysBoxBodyDesc& desc)
    {
        if (!m_world) return 0;
        return rphys_add_box_body(m_world, &desc);
    }

    std::uint32_t World::AddSphere(const RPhysSphereBodyDesc& desc)
    {
        if (!m_world) return 0;
        return rphys_add_sphere_body(m_world, &desc);
    }

    bool World::RemoveBody(std::uint32_t bodyId)
    {
        if (!m_world) return false;
        const int res = rphys_body_remove(m_world, bodyId);
        return res != 0;
    }

    bool World::GetPose(std::uint32_t bodyId, RPhysIsometry& outPose) const
    {
        if (!m_world) return false;
        return rphys_body_get_pose(m_world, bodyId, &outPose) != 0;
    }

    bool World::SetPose(std::uint32_t bodyId, const RPhysIsometry& pose)
    {
        if (!m_world) return false;
        return rphys_body_set_pose(m_world, bodyId, &pose) != 0;
    }

    bool World::GetVelocity(std::uint32_t bodyId, RPhysVelocity& outVel) const
    {
        if (!m_world) return false;
        return rphys_body_get_velocity(m_world, bodyId, &outVel) != 0;
    }

    bool World::SetVelocity(std::uint32_t bodyId, const RPhysVelocity& vel)
    {
        if (!m_world) return false;
        return rphys_body_set_velocity(m_world, bodyId, &vel) != 0;
    }

    bool World::ApplyImpulse(std::uint32_t bodyId, const RPhysVec3& impulse)
    {
        if (!m_world) return false;
        return rphys_body_apply_impulse(m_world, bodyId, impulse) != 0;
    }

    bool World::Raycast(const RPhysRayQuery& query, RPhysRayHit& outHit) const
    {
        if (!m_world) return false;

        RPhysRayHit tmp{};
        rphys_world_raycast(m_world, &query, &tmp);

        if (!tmp.hit)
            return false;

        outHit = tmp;
        return true;
    }

    bool World::CapsuleSweep(const RPhysCapsuleSweepQuery& query, RPhysCapsuleSweepHit& outHit) const
    {
        if (!m_world) return false;

        RPhysCapsuleSweepHit tmp{};
        rphys_world_capsule_sweep(m_world, &query, &tmp);

        if (!tmp.hit)
            return false;

        outHit = tmp;
        return true;
    }
}
