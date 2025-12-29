#pragma once

#include <cstdint>
#include <vector>
#include <unordered_map>
#include <optional>
#include <utility>

#include "include/RiftShared/Physics/PhysicsIds.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

// Forward-declare; actual definition is owned by riftphys-bullet.
namespace RiftPhys { class IRiftPhysics; }

#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

namespace RF::World {

    namespace WC = RF::Shared::Physics::WorldCoords;

    static_assert(WC::kHandedness == WC::Handedness::Left, "RiftWorld requires LH canonical world.");
    static_assert(WC::kUpAxisIndex == 1, "RiftWorld requires Y-up canonical world (AxisIndex=1).");

    struct Config {
        float chunkActivateRadiusM = 256.0f;
        float rebaseThresholdM = 4096.0f;
        float rebaseQuantizeM = 0.25f;
        bool  enableHysteresis = true;
        float chunkDeactivateRadiusM = 320.0f;
    };

    struct ActiveChunk {
        rterrain_bullet::ChunkKey key{};
        RF::EntityID              eid = RF::kInvalidEID; // terrain EID
        bool                      spawned{ false };
    };

    enum class HitKind : std::uint8_t { None = 0, Terrain, Entity };

    struct Hit {
        HitKind       kind{ HitKind::None };
        RF::EntityID  entity = RF::kInvalidEID;
        RF::EntityID  phys = RF::kInvalidEID; // backend phys id (same raw bits contract)
        float         fraction{ 1.0f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
    };

    struct RayDesc {
        RF::Vec3      fromW{};
        RF::Vec3      toW{};
        RF::EntityID  ignore = RF::kInvalidEID;
        std::uint32_t mask{ 0 };
    };

    struct CapsuleSweepDesc {
        RF::Vec3      fromW{};
        RF::Vec3      toW{};
        float         radius{ 0.35f };
        float         halfHeight{ 0.75f };
        float         allowedPenetration{ 0.02f };
        RF::EntityID  ignore = RF::kInvalidEID;
        std::uint32_t mask{ 0 };
    };

    class RiftWorld final {
    public:
        RiftWorld() = default;

        bool init(const Config& cfg,
            RiftPhys::IRiftPhysics& phys,
            rterrain_bullet::RiftTerrain& terrain);

        void shutdown();

        void set_interest_world_points(const std::vector<RF::Vec3>& pointsW);

        void tick(float dt);

        const RF::Vec3& originW() const noexcept { return originW_; }
        std::size_t debug_active_chunk_count() const noexcept { return active_.size(); }

        bool RaycastWorld(const RayDesc& desc, Hit& out) const noexcept;
        bool CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept;

        void BindPhysicsEntity(RF::EntityID physEid, RF::EntityID e);
        void UnbindPhysicsEntity(RF::EntityID physEid);
        std::optional<RF::EntityID> TryResolveEntity(RF::EntityID physEid) const noexcept;

    private:
        void stream_chunks_(const std::vector<RF::Vec3>& interestW);
        void ensure_chunk_active_(int tx, int tz, int cx, int cz);
        void retire_chunks_(const std::unordered_map<std::uint64_t, bool>& neededKeys);
        void maybe_rebase_(const std::vector<RF::Vec3>& interestW);

        static std::uint64_t chunk_key64_(int tx, int tz, int cx, int cz) noexcept;
        static RF::EntityID  chunk_eid32_(std::uint64_t key64, std::uint32_t salt) noexcept;
        static float         quantize_(float v, float q) noexcept;

    private:
        Config cfg_{};

        RiftPhys::IRiftPhysics* phys_ = nullptr;
        rterrain_bullet::RiftTerrain* terrain_ = nullptr;

        std::vector<RF::Vec3> interestW_;
        RF::Vec3 originW_{ 0,0,0 }; // canonical: rebase only X/Z; Y stays 0

        std::unordered_map<std::uint64_t, ActiveChunk> active_;
        std::unordered_map<std::uint32_t, RF::EntityID> physToEntity_;
    };

} // namespace RF::World
