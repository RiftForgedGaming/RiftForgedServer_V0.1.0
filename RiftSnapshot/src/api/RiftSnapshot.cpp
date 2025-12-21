#include "include/RiftSnapshot/RiftSnapshot.hpp"
#include <vector>
#include <cstdint>
#include <cstring>  // For memcpy, if needed in serialization

namespace RiftSnapshot {

    // Constructor to initialize snapshot with a server tick
    Snapshot::Snapshot(uint64_t tick)
        : m_tick(tick)
    {
        m_finalSnapshot.tick = tick;  // Initialize the tick
    }

    // Destructor for Snapshot (default, no cleanup necessary here)
    Snapshot::~Snapshot() {
        // No dynamic memory to free, so the destructor can be empty for now
    }

    // Gather N-1 snapshot (pre-physics) from RiftSyncServer provided data
    void Snapshot::gatherN1Snapshot(const std::vector<RF::EntitySnapshot>& entityData) {
        m_finalSnapshot.entitySnapshots = entityData;  // Populate entity data for N-1
    }

    // Gather N-0 snapshot (post-physics) from RiftSyncServer provided data
    void Snapshot::gatherN0Snapshot(const std::vector<RF::PhysicsSnapshot>& physicsData) {
        m_finalSnapshot.physicsSnapshots = physicsData;  // Populate physics data for N-0
    }

    // Hash the snapshot data (SHA-256)
    std::vector<uint8_t> Snapshot::getSnapshotHash() const {
        // Serialize the snapshot to bytes (This will be done in the RiftHandler layer, not here)
        // This method should focus on just the hash generation, not serialization.

        std::vector<uint8_t> serializedData;

        // Serialize tick into the vector
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 56) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 48) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 40) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 32) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 24) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 16) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> 8) & 0xFF));
        serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick) & 0xFF));

        // Serialize entity snapshots
        for (const auto& entity : m_finalSnapshot.entitySnapshots) {
            // Serialize entity id (uint32_t)
            for (int i = 3; i >= 0; --i) {
                serializedData.push_back(static_cast<uint8_t>((entity.id >> (i * 8)) & 0xFF));
            }

            // Serialize position (Vec3)
            float pos_val_x = std::get<0>(entity.position);  // Access tuple element by index
            float pos_val_y = std::get<1>(entity.position);
            float pos_val_z = std::get<2>(entity.position);
            uint8_t* pos_ptr_x = reinterpret_cast<uint8_t*>(&pos_val_x);
            uint8_t* pos_ptr_y = reinterpret_cast<uint8_t*>(&pos_val_y);
            uint8_t* pos_ptr_z = reinterpret_cast<uint8_t*>(&pos_val_z);
            serializedData.insert(serializedData.end(), pos_ptr_x, pos_ptr_x + sizeof(float));
            serializedData.insert(serializedData.end(), pos_ptr_y, pos_ptr_y + sizeof(float));
            serializedData.insert(serializedData.end(), pos_ptr_z, pos_ptr_z + sizeof(float));

            // Serialize velocity (Vec3)
            float vel_val_x = std::get<0>(entity.velocity);  // Access tuple element by index
            float vel_val_y = std::get<1>(entity.velocity);
            float vel_val_z = std::get<2>(entity.velocity);
            uint8_t* vel_ptr_x = reinterpret_cast<uint8_t*>(&vel_val_x);
            uint8_t* vel_ptr_y = reinterpret_cast<uint8_t*>(&vel_val_y);
            uint8_t* vel_ptr_z = reinterpret_cast<uint8_t*>(&vel_val_z);
            serializedData.insert(serializedData.end(), vel_ptr_x, vel_ptr_x + sizeof(float));
            serializedData.insert(serializedData.end(), vel_ptr_y, vel_ptr_y + sizeof(float));
            serializedData.insert(serializedData.end(), vel_ptr_z, vel_ptr_z + sizeof(float));

            // Serialize health (float)
            float health_val = entity.health;
            uint8_t* health_ptr = reinterpret_cast<uint8_t*>(&health_val);
            serializedData.insert(serializedData.end(), health_ptr, health_ptr + sizeof(float));

            // Serialize status effects (vector of strings)
            uint32_t statusEffectsSize = static_cast<uint32_t>(entity.statusEffects.size());
            for (int i = 3; i >= 0; --i) {
                serializedData.push_back(static_cast<uint8_t>((statusEffectsSize >> (i * 8)) & 0xFF));
            }

            for (const auto& effect : entity.statusEffects) {
                uint32_t effectLength = static_cast<uint32_t>(effect.size());
                for (int i = 3; i >= 0; --i) {
                    serializedData.push_back(static_cast<uint8_t>((effectLength >> (i * 8)) & 0xFF));
                }
                serializedData.insert(serializedData.end(), effect.begin(), effect.end());
            }
        }

        // Serialize physics snapshots
        for (const auto& physics : m_finalSnapshot.physicsSnapshots) {
            // Serialize entity id (uint32_t)
            for (int i = 3; i >= 0; --i) {
                serializedData.push_back(static_cast<uint8_t>((physics.id >> (i * 8)) & 0xFF));
            }

            // Serialize position (Vec3)
            float pos_val_x = std::get<0>(physics.newPosition);  // Access tuple element by index
            float pos_val_y = std::get<1>(physics.newPosition);
            float pos_val_z = std::get<2>(physics.newPosition);
            uint8_t* pos_ptr_x = reinterpret_cast<uint8_t*>(&pos_val_x);
            uint8_t* pos_ptr_y = reinterpret_cast<uint8_t*>(&pos_val_y);
            uint8_t* pos_ptr_z = reinterpret_cast<uint8_t*>(&pos_val_z);
            serializedData.insert(serializedData.end(), pos_ptr_x, pos_ptr_x + sizeof(float));
            serializedData.insert(serializedData.end(), pos_ptr_y, pos_ptr_y + sizeof(float));
            serializedData.insert(serializedData.end(), pos_ptr_z, pos_ptr_z + sizeof(float));

            // Serialize velocity (Vec3)
            float vel_val_x = std::get<0>(physics.newVelocity);  // Access tuple element by index
            float vel_val_y = std::get<1>(physics.newVelocity);
            float vel_val_z = std::get<2>(physics.newVelocity);
            uint8_t* vel_ptr_x = reinterpret_cast<uint8_t*>(&vel_val_x);
            uint8_t* vel_ptr_y = reinterpret_cast<uint8_t*>(&vel_val_y);
            uint8_t* vel_ptr_z = reinterpret_cast<uint8_t*>(&vel_val_z);
            serializedData.insert(serializedData.end(), vel_ptr_x, vel_ptr_x + sizeof(float));
            serializedData.insert(serializedData.end(), vel_ptr_y, vel_ptr_y + sizeof(float));
            serializedData.insert(serializedData.end(), vel_ptr_z, vel_ptr_z + sizeof(float));

            // Serialize rotation (Quaternion)
            float rot_val_x = std::get<0>(physics.rotation);  // Access tuple element by index
            float rot_val_y = std::get<1>(physics.rotation);
            float rot_val_z = std::get<2>(physics.rotation);
            float rot_val_w = std::get<3>(physics.rotation);
            uint8_t* rot_ptr_x = reinterpret_cast<uint8_t*>(&rot_val_x);
            uint8_t* rot_ptr_y = reinterpret_cast<uint8_t*>(&rot_val_y);
            uint8_t* rot_ptr_z = reinterpret_cast<uint8_t*>(&rot_val_z);
            uint8_t* rot_ptr_w = reinterpret_cast<uint8_t*>(&rot_val_w);
            serializedData.insert(serializedData.end(), rot_ptr_x, rot_ptr_x + sizeof(float));
            serializedData.insert(serializedData.end(), rot_ptr_y, rot_ptr_y + sizeof(float));
            serializedData.insert(serializedData.end(), rot_ptr_z, rot_ptr_z + sizeof(float));
            serializedData.insert(serializedData.end(), rot_ptr_w, rot_ptr_w + sizeof(float));
        }

        // Compute SHA-256 hash using libsodium
        return computeSHA256Hash(serializedData);
    }

    // Verify the snapshot hash (check integrity)
    bool Snapshot::verifySnapshotHash(const std::vector<uint8_t>& expectedHash) const {
        // Get the current hash of the snapshot
        std::vector<uint8_t> currentHash = getSnapshotHash();

        // Compare current hash with the expected hash
        return currentHash == expectedHash;
    }

    // Helper function for computing SHA-256 hash of the snapshot data
    std::vector<uint8_t> computeSHA256Hash(const std::vector<uint8_t>& data) {
        unsigned char hash[crypto_hash_sha256_BYTES];

        // Call libsodium's SHA-256 hash function
        crypto_hash_sha256(hash, data.data(), data.size());

        // Return the hash as a vector
        return std::vector<uint8_t>(hash, hash + crypto_hash_sha256_BYTES);
    }

}
