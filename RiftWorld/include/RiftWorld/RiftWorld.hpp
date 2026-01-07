#pragma once

#include <cstdint>
#include <vector>
#include <unordered_map>
#include <optional>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"

// FULL INCLUDE: Required for value-type member rterrain_bullet::ChunkKey
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

namespace RF::Physics { class IRiftPhysics; }

namespace RF::World {

    namespace WC = RF::Shared::Physics::WorldCoords;

    static_assert(WC::kHandedness == WC::Handedness::Left, "RiftWorld requires LH canonical world.");
    static_assert(WC::kUpAxisIndex == 1, "RiftWorld requires Y-up canonical world.");

    struct Config {
        float chunkActivateRadiusM = 256.0f;
        float chunkDeactivateRadiusM = 320.0f; // Hysteresis buffer
        float rebaseThresholdM = 4096.0f;      // Distance from local origin before rebase
        float rebaseQuantizeM = 0.25f;         // Stepping for rebase delta
        bool  enableHysteresis = true;
    };

    struct ActiveChunk {
        rterrain_bullet::ChunkKey key{};
        RF::EntityID              eid = RF::kInvalidEID;
        bool                      spawned{ false };
    };

    enum class HitKind : std::uint8_t { None = 0, Terrain, Entity };

    struct Hit {
        HitKind       kind{ HitKind::None };
        RF::EntityID  entity = RF::kInvalidEID;
        RF::EntityID  physId = RF::kInvalidEID;
        float         fraction{ 1.0f };
        RF::Vec3      pointW{};
        RF::Vec3      normalW{};
    };

    struct RayDesc {
        RF::Vec3      fromW{};
        RF::Vec3      toW{};
        RF::EntityID  ignore = RF::kInvalidEID;
        std::uint32_t mask{ 0xFFFFFFFF };
    };

    struct CapsuleSweepDesc {
        RF::Vec3 fromW{};
        RF::Vec3 toW{};
        float radius{ 0.0f };
        float halfHeight{ 0.0f }; // Distance from center to flat end
        RF::EntityID ignore = RF::kInvalidEID;
        std::uint32_t mask{ 0xFFFFFFFF };
    };

    class RiftWorld final {
    public:
        RiftWorld() = default;

        bool init(const Config& cfg,
            RF::Physics::IRiftPhysics& phys,
            rterrain_bullet::RiftTerrain& terrain);

        void shutdown();

        /**
         * @brief Updates terrain streaming and handles world rebasing.
         */
        void tick(float dt, const std::vector<RF::Vec3>& interestW);

        // --- Coordinate Mapping ---

        const RF::Vec3& originW() const noexcept { return originW_; }

        /** @brief Map World coordinate to Physics Local coordinate */
        inline RF::Vec3 ToLocal(const RF::Vec3& worldPos) const {
            return worldPos - originW_;
        }

        /** @brief Map Physics Local coordinate to World coordinate */
        inline RF::Vec3 ToWorld(const RF::Vec3& localPos) const {
            return localPos + originW_;
        }

        // --- Queries ---

        bool Raycast(const RayDesc& desc, Hit& out) const noexcept;
        bool CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept;

        // Alias for AbilityHooks compatibility
        bool RaycastWorld(const RayDesc& desc, Hit& out) const noexcept {
            return Raycast(desc, out);
        }
        // --- Entity Resolution ---

        void BindPhysicsEntity(RF::EntityID physId, RF::EntityID gameId);
        void UnbindPhysicsEntity(RF::EntityID physId);
        std::optional<RF::EntityID> ResolveEntity(RF::EntityID physId) const noexcept;

        const std::unordered_map<std::uint32_t, RF::EntityID>& GetPhysToEntityMap() const noexcept {
            return physToEntity_;
        }
    private:
        void stream_chunks_(const std::vector<RF::Vec3>& interestW);
        void ensure_chunk_active_(const rterrain_bullet::ChunkKey& key);
        void retire_chunks_(const std::unordered_map<std::uint64_t, bool>& neededKeys);

        /**
         * @brief Detects if interest points are too far from origin and signals a rebase.
         */
        void maybe_rebase_(const std::vector<RF::Vec3>& interestW);

        // --- Internal Deterministic Utilities ---

        static std::uint64_t hash_chunk_(const rterrain_bullet::ChunkKey& key) noexcept;

        /**
         * @brief Snaps a value to the nearest multiple of q.
         * Used for deterministic world rebase stepping.
         */
        static float quantize_(float v, float q) noexcept;

    private:
        Config cfg_{};

        RF::Physics::IRiftPhysics* phys_ = nullptr;
        rterrain_bullet::RiftTerrain* terrain_ = nullptr;

        // The world-space position of the physics local origin (0,0,0)
        RF::Vec3 originW_{ 0.0f, 0.0f, 0.0f };

        std::unordered_map<std::uint64_t, ActiveChunk> active_;
        std::unordered_map<std::uint32_t, RF::EntityID> physToEntity_;
    };

} // namespace RF::World