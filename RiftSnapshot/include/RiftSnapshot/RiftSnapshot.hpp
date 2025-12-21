#pragma once

#include "include/RiftShared/Ids.hpp"
#include <vector>
#include <cstdint>
#include <optional>
#include <string>
#include <sodium.h>  // Include libsodium for hashing

// Forward declarations of the data types we expect to receive from RiftSyncServer
namespace RF {
    using EntityID = EntityID;
    using Vec3 = std::tuple<float, float, float>;
    using Quaternion = std::tuple<float, float, float, float>;

    struct EntitySnapshot {
        EntityID id;
        Vec3 position;
        Vec3 velocity;
        float health;
        std::vector<std::string> statusEffects;  // Example: list of active status effects
    };

    struct PhysicsSnapshot {
        EntityID id;
        Vec3 newPosition;
        Vec3 newVelocity;
        Quaternion rotation;
    };

    struct FinalSnapshot {
        std::vector<EntitySnapshot> entitySnapshots;
        std::vector<PhysicsSnapshot> physicsSnapshots;
        uint64_t tick;  // Server tick for consistency
    };
}

namespace RiftSnapshot {

    // Snapshot class to hold and manage the state gathered by RiftSyncServer
    class Snapshot {
    public:
        // Constructor to initialize snapshot with a server tick
        Snapshot(uint64_t tick);
        ~Snapshot();

        // Methods to gather N-1 (pre-physics) and N-0 (post-physics) snapshots
        void gatherN1Snapshot(const std::vector<RF::EntitySnapshot>& entityData);
        void gatherN0Snapshot(const std::vector<RF::PhysicsSnapshot>& physicsData);

        // Accessors for the snapshot data
        const RF::FinalSnapshot& getSnapshotData() const { return m_finalSnapshot; }

        // Hash the snapshot data (SHA-256)
        std::vector<uint8_t> getSnapshotHash() const;

        // Method to verify the hash against a previously computed hash
        bool verifySnapshotHash(const std::vector<uint8_t>& expectedHash) const;

    private:
        uint64_t m_tick;  // Server tick associated with the snapshot
        RF::FinalSnapshot m_finalSnapshot;  // Final snapshot structure holding N-1 and N-0 data
    };

    // Helper function for computing SHA-256 hash of the snapshot data
    std::vector<uint8_t> computeSHA256Hash(const std::vector<uint8_t>& data);
}
