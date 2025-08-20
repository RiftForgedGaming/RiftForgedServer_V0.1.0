#include "pch.h"
#include "../../include/RiftPhys/RiftPhysFactory.hpp"

// Include your concrete implementation.
// Replace with your real class header:
#include "../core/BulletAdapter/BulletAdapter.hpp"   // class BulletPhysics : public IRiftPhysics

namespace RiftPhys {
    std::unique_ptr<IRiftPhysics> CreateRiftPhysics(bool topDown) {
        // If your Bullet backend needs config, prepare it here.
        // Example:
        // BulletPhysics::Config cfg{};
        // cfg.gravityY = topDown ? 0.0f : -9.81f;
        // cfg.enableCCD = true;
        // return std::make_unique<BulletPhysics>(cfg);

        return std::make_unique<BulletAdapter>(topDown);
    }
}
