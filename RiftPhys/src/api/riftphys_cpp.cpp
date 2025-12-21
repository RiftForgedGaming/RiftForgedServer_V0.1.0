// File: RiftPhys/src/api/riftphys-rust_cpp.cpp
#include "pch.h"
#include "../../Include/riftphys-rust/riftphys_cpp.hpp"

namespace RiftPhysRust
{
    std::uint32_t World::AbiVersion() noexcept
    {
        return rphys_get_abi_version();
    }

    const char* World::BuildId() noexcept
    {
        return rphys_get_build_id();
    }

    const char* World::LastErrorMessage() noexcept
    {
        return rphys_last_error_message();
    }

    std::uint32_t World::LastErrorCopy(char* dst, std::uint32_t cap, std::uint32_t& outLen) noexcept
    {
        outLen = 0;
        return rphys_last_error_copy(dst, cap, &outLen);
    }


    WorldCreateResult World::Create(std::uint32_t maxBodies, std::uint32_t maxColliders) noexcept
    {
        WorldCreateResult out{};

        // Fail-fast: ABI mismatch means you are running the wrong DLL/SO.
        if (rphys_get_abi_version() != RPHYS_ABI_VERSION)
        {
            // Best-available signal without inventing new result codes.
            out.result = RPHYS_ERR_INTERNAL;
            out.world.reset();
            return out;
        }

        RPhysWorld* w = rphys_world_create(maxBodies, maxColliders);
        if (!w)
        {
            // Create failed (OOM/etc). Use LastErrorMessage() for specifics if provided by the C layer.
            out.result = RPHYS_ERR_NULL;
            out.world.reset();
            return out;
        }

        out.result = RPHYS_OK;
        out.world = std::unique_ptr<World>(new World(w));
        return out;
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

    RPhysResult World::SetEpoch(std::uint64_t epoch) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_set_epoch(m_world, epoch);
    }

    RPhysResult World::SetRngSeed(std::uint64_t seed) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_set_rng_seed(m_world, seed);
    }

    RPhysResult World::Step(float dt) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_step(m_world, dt);
    }

    RPhysResult World::StepEx(const RPhysStepParams& params) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        RPhysStepParams p = params;
        p.size_bytes = sizeof(RPhysStepParams);

        return rphys_world_step_ex(m_world, &p);
    }

    RPhysResult World::GetTickIndex(std::uint64_t& outTick) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_tick_index(m_world, &outTick);
    }

    RPhysResult World::GetNumBodies(std::uint32_t& outNum) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_num_bodies(m_world, &outNum);
    }

    RPhysResult World::GetStepHash(RPhysHash32& outHash) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_get_step_hash(m_world, &outHash);
    }

    RPhysResult World::StepAndHash(float dt, RPhysHash32& outHash) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_step_and_hash(m_world, dt, &outHash);
    }

    RPhysResult World::AddCapsule(const RPhysCapsuleBodyDesc& desc, std::uint32_t& outBodyId) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        outBodyId = RPHYS_INVALID_BODY_ID;
        return rphys_add_capsule_body(m_world, &desc, &outBodyId);
    }

    RPhysResult World::AddBox(const RPhysBoxBodyDesc& desc, std::uint32_t& outBodyId) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        outBodyId = RPHYS_INVALID_BODY_ID;
        return rphys_add_box_body(m_world, &desc, &outBodyId);
    }

    RPhysResult World::AddSphere(const RPhysSphereBodyDesc& desc, std::uint32_t& outBodyId) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        outBodyId = RPHYS_INVALID_BODY_ID;
        return rphys_add_sphere_body(m_world, &desc, &outBodyId);
    }

    RPhysResult World::RemoveBody(std::uint32_t bodyId) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_remove(m_world, bodyId);
    }

    RPhysResult World::GetPose(std::uint32_t bodyId, RPhysIsometry& outPose) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_get_pose(m_world, bodyId, &outPose);
    }

    RPhysResult World::SetPose(std::uint32_t bodyId, const RPhysIsometry& pose) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_set_pose(m_world, bodyId, &pose);
    }

    RPhysResult World::GetVelocity(std::uint32_t bodyId, RPhysVelocity& outVel) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_get_velocity(m_world, bodyId, &outVel);
    }

    RPhysResult World::SetVelocity(std::uint32_t bodyId, const RPhysVelocity& vel) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_set_velocity(m_world, bodyId, &vel);
    }

    RPhysResult World::ApplyImpulse(std::uint32_t bodyId, const RPhysVec3& impulse) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_body_apply_impulse(m_world, bodyId, impulse);
    }

    RPhysResult World::Raycast(const RPhysRayQuery& query, RPhysRayHit& outHit) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        // Deterministic init so callers never read stale data if they screw up and ignore the result.
        outHit = RPhysRayHit{};
        return rphys_world_raycast(m_world, &query, &outHit);
    }

    RPhysResult World::CapsuleSweep(const RPhysCapsuleSweepQuery& query, RPhysCapsuleSweepHit& outHit) const noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        outHit = RPhysCapsuleSweepHit{};
        return rphys_world_capsule_sweep(m_world, &query, &outHit);
    }

    RPhysResult World::SetHeightfieldI16(const RPhysHeightfieldDesc& hf,
        float origin_x, float origin_z,
        float y_offset) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        RPhysHeightfieldDesc tmp = hf;
        tmp.size_bytes = sizeof(RPhysHeightfieldDesc);

        return rphys_world_set_heightfield_i16(m_world, &tmp, origin_x, origin_z, y_offset);
    }

    RPhysResult World::SetHeightfieldRaw32Square(const uint8_t* bytes,
        uint32_t bytes_len,
        float world_size_x,
        float world_size_z,
        float origin_x,
        float origin_z,
        float y_offset) noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;

        return rphys_world_set_heightfield_raw32_square(
            m_world, bytes, bytes_len,
            world_size_x, world_size_z,
            origin_x, origin_z, y_offset);
    }

    RPhysResult World::ClearHeightfield() noexcept
    {
        AssertValid_();
        if (!m_world) return RPHYS_ERR_NULL;
        return rphys_world_clear_heightfield(m_world);
    }

} // namespace RiftPhysRust
