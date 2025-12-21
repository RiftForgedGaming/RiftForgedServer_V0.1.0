// File: riftphys-bullet/src/api/IRiftPhysics.cpp
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"

// This include is allowed HERE (cpp), not in the game-facing header:
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"

namespace RiftPhys {
    std::unique_ptr<IRiftPhysics> CreateBulletPhysics() {
        return MakeBulletPhysics(); // implemented in RiftPhysicsAPI.cpp
    }
}
