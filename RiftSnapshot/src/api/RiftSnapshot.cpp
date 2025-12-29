#include "include/RiftSnapshot/RiftSnapshot.hpp"
#include <vector>
#include <cstdint>
#include <cstring>

namespace RiftSnapshot {

    // --- HELPER FUNCTION ---
    std::vector<uint8_t> computeSHA256Hash(const std::vector<uint8_t>& data) {
        unsigned char hash[crypto_hash_sha256_BYTES];
        crypto_hash_sha256(hash, data.data(), data.size());
        return std::vector<uint8_t>(hash, hash + crypto_hash_sha256_BYTES);
    }

    Snapshot::Snapshot(uint64_t tick) : m_tick(tick) {
        m_finalSnapshot.tick = tick;
    }

    Snapshot::~Snapshot() {}

    void Snapshot::gatherN1Snapshot(const std::vector<RF::EntitySnapshot>& entityData) {
        m_finalSnapshot.entitySnapshots = entityData;
    }

    void Snapshot::gatherN0Snapshot(const std::vector<RF::PhysicsSnapshot>& physicsData) {
        m_finalSnapshot.physicsSnapshots = physicsData;
    }

    // --- CORE HASH LOGIC (Direct Member Access Refactor) ---
    std::vector<uint8_t> Snapshot::getSnapshotHash() const {
        std::vector<uint8_t> serializedData;
        serializedData.reserve(1024);

        // 1. Serialize Tick
        for (int i = 7; i >= 0; --i) {
            serializedData.push_back(static_cast<uint8_t>((m_finalSnapshot.tick >> (i * 8)) & 0xFF));
        }

        // 2. Serialize Entity Snapshots
        for (const auto& entity : m_finalSnapshot.entitySnapshots) {
            const uint32_t rawId = entity.id.v;
            for (int i = 3; i >= 0; --i) {
                serializedData.push_back(static_cast<uint8_t>((rawId >> (i * 8)) & 0xFF));
            }

            // Position (RF::Vec3 uses .x, .y, .z)
            float pos[3] = { entity.position.x, entity.position.y, entity.position.z };
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(pos), reinterpret_cast<uint8_t*>(pos) + sizeof(pos));

            // Velocity (RF::Vec3 uses .x, .y, .z)
            float vel[3] = { entity.velocity.x, entity.velocity.y, entity.velocity.z };
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(vel), reinterpret_cast<uint8_t*>(vel) + sizeof(vel));

            // Health
            float health_val = entity.health;
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(&health_val), reinterpret_cast<uint8_t*>(&health_val) + sizeof(float));

            // Status Effects (Size-prefixed)
            uint32_t sz = static_cast<uint32_t>(entity.statusEffects.size());
            for (int i = 3; i >= 0; --i) serializedData.push_back(static_cast<uint8_t>((sz >> (i * 8)) & 0xFF));

            for (const auto& effect : entity.statusEffects) {
                uint32_t len = static_cast<uint32_t>(effect.size());
                for (int i = 3; i >= 0; --i) serializedData.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
                serializedData.insert(serializedData.end(), effect.begin(), effect.end());
            }
        }

        // 3. Serialize Physics Snapshots
        for (const auto& physics : m_finalSnapshot.physicsSnapshots) {
            const uint32_t rawPhysId = physics.id.v;
            for (int i = 3; i >= 0; --i) {
                serializedData.push_back(static_cast<uint8_t>((rawPhysId >> (i * 8)) & 0xFF));
            }

            // NewPosition (RF::Vec3)
            float pPos[3] = { physics.newPosition.x, physics.newPosition.y, physics.newPosition.z };
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(pPos), reinterpret_cast<uint8_t*>(pPos) + sizeof(pPos));

            // NewVelocity (RF::Vec3)
            float pVel[3] = { physics.newVelocity.x, physics.newVelocity.y, physics.newVelocity.z };
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(pVel), reinterpret_cast<uint8_t*>(pVel) + sizeof(pVel));

            // Rotation (RF::Quaternion uses .x, .y, .z, .w)
            float rot[4] = { physics.rotation.x, physics.rotation.y, physics.rotation.z, physics.rotation.w };
            serializedData.insert(serializedData.end(), reinterpret_cast<uint8_t*>(rot), reinterpret_cast<uint8_t*>(rot) + sizeof(rot));
        }

        return computeSHA256Hash(serializedData);
    }

    bool Snapshot::verifySnapshotHash(const std::vector<uint8_t>& expectedHash) const {
        return getSnapshotHash() == expectedHash;
    }

} // namespace RiftSnapshot