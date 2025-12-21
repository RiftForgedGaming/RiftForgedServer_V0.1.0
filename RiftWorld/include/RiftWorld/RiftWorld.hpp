// File: RiftWorld/include/RiftWorld/RiftWorld.hpp
#pragma once

#include <cstdint>
#include <vector>
#include <unordered_map>
#include <optional>

#include "include/RiftShared/Physics/PhysicsIds.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftState/RiftState.hpp"

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

namespace RF::World {

    struct Config {
        float chunkActivateRadiusM = 256.0f;
        float rebaseThresholdM = 4096.0f;
        float rebaseQuantizeM = 0.25f;
        bool  enableHysteresis = true;
        float chunkDeactivateRadiusM = 320.0f;
    };

    struct ActiveChunk {
        rterrain_bullet::ChunkKey key{};
        RF::PhysicsBullet::EID    eid{ 0 };
        bool                      spawned{ false };
    };

    // =====================================================================
    // Query Truth owned by RiftWorld (world-space in / world-space out)
    // =====================================================================

    enum class HitKind : std::uint8_t { None = 0, Terrain, Entity };

    struct Hit {
        HitKind       kind{ HitKind::None };
        RF::EntityID  entity{ RF::kInvalidEID };   // valid only if kind==Entity and mapped
        std::uint32_t physEid{ 0 };                // raw physics EID (terrain or entity)
        float         fraction{ 1.0f };            // [0..1]
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
    };

    struct RayDesc {
        RF::Vec3      fromW{};
        RF::Vec3      toW{};
        RF::EntityID  ignore{ RF::kInvalidEID };   // optional (requires mapping)
        std::uint32_t mask{ 0 };
    };

    struct CapsuleSweepDesc {
        RF::Vec3      fromW{};
        RF::Vec3      toW{};
        float         radius{ 0.35f };
        float         halfHeight{ 0.75f };
        float         allowedPenetration{ 0.02f };
        RF::EntityID  ignore{ RF::kInvalidEID };   // optional (requires mapping)
        std::uint32_t mask{ 0 };
    };

    struct ArrowProjectile {
        RF::Vec3    fromW{};
        RF::Vec3    toW{};       // For ballistic, you generally don't know "to" up front.
        RF::EntityID ignore{ RF::kInvalidEID };
        std::uint32_t mask{};
        RF::Vec3    velocity{ 0 }; // OK
        RF::Vec3    gravity{ 0 };  // OK
        RF::Vec3    yawAngle{ 0 }; // "yaw" should not be Vec3; also unclear purpose.
    };

    class RiftWorld final {
    public:
        RiftWorld() = default;

        bool init(const Config& cfg,
            RF::RiftState& state,
            RiftPhys::IRiftPhysics& phys,
            rterrain_bullet::RiftTerrain& terrain);

        void shutdown();

        void set_interest_entities(const std::vector<RF::EntityID>& ents);

        void tick(float dt);

        const RF::Vec3& originW() const noexcept { return originW_; }
        std::size_t debug_active_chunk_count() const noexcept { return active_.size(); }

        // ---------------- Query Truth API ----------------
        bool RaycastWorld(const RayDesc& desc, Hit& out) const noexcept;
        bool CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept;

        // Optional: entity mapping for non-terrain physics bodies (when you add them)
        void BindPhysicsEntity(std::uint32_t physEid, RF::EntityID e);
        void UnbindPhysicsEntity(std::uint32_t physEid);
        std::optional<RF::EntityID> TryResolveEntity(std::uint32_t physEid) const noexcept;

    private:
        void gather_interest_world_points_(std::vector<RF::Vec3>& outW) const;
        void stream_chunks_(const std::vector<RF::Vec3>& interestW);
        void ensure_chunk_active_(int tx, int ty, int cx, int cy);
        void retire_chunks_(const std::unordered_map<std::uint64_t, bool>& neededKeys);
        void maybe_rebase_(const std::vector<RF::Vec3>& interestW);

        static std::uint64_t chunk_key64_(int tx, int ty, int cx, int cy) noexcept;
        static RF::PhysicsBullet::EID chunk_eid32_(std::uint64_t key64) noexcept;
        static float quantize_(float v, float q) noexcept;

    private:
        Config cfg_{};

        RF::RiftState* state_ = nullptr;
        RiftPhys::IRiftPhysics* phys_ = nullptr;
        rterrain_bullet::RiftTerrain* terrain_ = nullptr;

        std::vector<RF::EntityID> interestEnts_;
        RF::Vec3 originW_{ 0,0,0 };

        std::unordered_map<std::uint64_t, ActiveChunk> active_;

        // physEid -> EntityID mapping (only needed for dynamic bodies; terrain uses PhysicsIds)
        std::unordered_map<std::uint32_t, RF::EntityID> physToEntity_;
    };

} // namespace RF::World
