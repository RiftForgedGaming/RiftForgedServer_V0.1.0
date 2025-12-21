// File: riftphys_cpp.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>
#include <utility>
#include <cassert>

#include "riftphys_c.h"

static_assert(sizeof(RPhysVec3) == 12, "ABI: RPhysVec3 size mismatch");
static_assert(sizeof(RPhysQuat) == 16, "ABI: RPhysQuat size mismatch");
static_assert(sizeof(RPhysIsometry) == 28, "ABI: RPhysIsometry size mismatch");
static_assert(sizeof(RPhysVelocity) == 24, "ABI: RPhysVelocity size mismatch");
static_assert(sizeof(RPhysHash32) == RPHYS_STEP_HASH_BYTES, "ABI: RPhysHash32 size mismatch");
static_assert(offsetof(RPhysHeightfieldDesc, heights) % alignof(void*) == 0,
    "ABI: heights pointer misaligned");
static_assert(sizeof(RPhysHeightfieldDesc) >=
    offsetof(RPhysHeightfieldDesc, heights) + sizeof(const int16_t*),
    "ABI: RPhysHeightfieldDesc truncated");
static_assert(alignof(RPhysVec3) == 4);
static_assert(alignof(RPhysQuat) == 4);
static_assert(offsetof(RPhysIsometry, rot) == 12);

static_assert(sizeof(RPhysMaterial) == 12);

static_assert(sizeof(RPhysStepParams) == 20);
static_assert(offsetof(RPhysStepParams, dt) == 16);

static_assert(sizeof(RPhysRayQuery) == 32);
static_assert(sizeof(RPhysRayHit) == 36);
static_assert(sizeof(RPhysCapsuleSweepQuery) == 36);
static_assert(sizeof(RPhysCapsuleSweepHit) == 40);

static_assert(sizeof(RPhysCapsuleBodyDesc) == 84);
static_assert(sizeof(RPhysSphereBodyDesc) == 80);
static_assert(sizeof(RPhysBoxBodyDesc) == 88);

namespace RiftPhysRust
{
    class World;

    struct WorldCreateResult
    {
        RPhysResult result{ RPHYS_ERR_NULL };
        std::unique_ptr<World> world; // non-null only when result == RPHYS_OK
    };

    class World
    {
    public:
        // Factory: no zombie worlds.
        static WorldCreateResult Create(std::uint32_t maxBodies, std::uint32_t maxColliders) noexcept;

        ~World() noexcept;

        World(const World&) = delete;
        World& operator=(const World&) = delete;

        World(World&& other) noexcept;
        World& operator=(World&& other) noexcept;

        bool IsValid() const noexcept { return m_world != nullptr; }

        // ABI introspection / diagnostics
        static std::uint32_t AbiVersion() noexcept;
        static const char* BuildId() noexcept;
        static const char* LastErrorMessage() noexcept; // TLS, ephemeral
        static std::uint32_t LastErrorCopy(char* dst, std::uint32_t cap, std::uint32_t& outLen) noexcept;

        // lifecycle-ish
        [[nodiscard]] RPhysResult SetEpoch(std::uint64_t epoch) noexcept;
        [[nodiscard]] RPhysResult SetRngSeed(std::uint64_t seed) noexcept;

        // stepping
        [[nodiscard]] RPhysResult Step(float dt) noexcept;
        [[nodiscard]] RPhysResult StepEx(const RPhysStepParams& params) noexcept;

        // determinism / diagnostics
        [[nodiscard]] RPhysResult GetTickIndex(std::uint64_t& outTick) const noexcept;
        [[nodiscard]] RPhysResult GetNumBodies(std::uint32_t& outNum) const noexcept;
        [[nodiscard]] RPhysResult GetStepHash(RPhysHash32& outHash) const noexcept;
        [[nodiscard]] RPhysResult StepAndHash(float dt, RPhysHash32& outHash) noexcept;

        // bodies
        [[nodiscard]] RPhysResult AddCapsule(const RPhysCapsuleBodyDesc& desc, std::uint32_t& outBodyId) noexcept;
        [[nodiscard]] RPhysResult AddBox(const RPhysBoxBodyDesc& desc, std::uint32_t& outBodyId) noexcept;
        [[nodiscard]] RPhysResult AddSphere(const RPhysSphereBodyDesc& desc, std::uint32_t& outBodyId) noexcept;
        [[nodiscard]] RPhysResult RemoveBody(std::uint32_t bodyId) noexcept;

        // state
        [[nodiscard]] RPhysResult GetPose(std::uint32_t bodyId, RPhysIsometry& outPose) const noexcept;
        [[nodiscard]] RPhysResult SetPose(std::uint32_t bodyId, const RPhysIsometry& pose) noexcept;
        [[nodiscard]] RPhysResult GetVelocity(std::uint32_t bodyId, RPhysVelocity& outVel) const noexcept;
        [[nodiscard]] RPhysResult SetVelocity(std::uint32_t bodyId, const RPhysVelocity& vel) noexcept;
        [[nodiscard]] RPhysResult ApplyImpulse(std::uint32_t bodyId, const RPhysVec3& impulse) noexcept;

        // queries
        // Returns result code. If RPHYS_OK, outHit contains valid hit/miss data.
        [[nodiscard]] RPhysResult Raycast(const RPhysRayQuery& query, RPhysRayHit& outHit) const noexcept;
        [[nodiscard]] RPhysResult CapsuleSweep(const RPhysCapsuleSweepQuery& query, RPhysCapsuleSweepHit& outHit) const noexcept;
        // heightfield toggles
        [[nodiscard]] RPhysResult SetHeightfieldEnabled(bool enabled) noexcept;

        // heightfield
        // NOTE: Ownership/lifetime of hf.heights is defined by the C API contract (copy vs borrow).
        [[nodiscard]] RPhysResult SetHeightfieldI16(const RPhysHeightfieldDesc& hf,
            float origin_x, float origin_z,
            float y_offset) noexcept;

        [[nodiscard]] RPhysResult SetHeightfieldRaw32Square(const uint8_t* bytes,
            uint32_t bytes_len,
            float world_size_x,
            float world_size_z,
            float origin_x,
            float origin_z,
            float y_offset) noexcept;

        [[nodiscard]] RPhysResult ClearHeightfield() noexcept;

        RPhysWorld* Raw() noexcept { return m_world; }
        const RPhysWorld* Raw() const noexcept { return m_world; }

    private:    
        explicit World(RPhysWorld* w) noexcept : m_world(w) {}

        inline void AssertValid_() const noexcept
        {
#ifndef NDEBUG
            assert(m_world && "RiftPhysRust::World is null (moved-from or Create() failed)");
#endif
        }

        RPhysWorld* m_world = nullptr;
    };

    // Simple POD helpers (keep if you like them).
    // constexpr is fine here because these are literal types.
    inline constexpr RPhysVec3 MakeVec3(float x, float y, float z) noexcept { return RPhysVec3{ x, y, z }; }
    inline constexpr RPhysQuat MakeQuat(float x, float y, float z, float w) noexcept { return RPhysQuat{ x, y, z, w }; }

} // namespace RiftPhysRust
