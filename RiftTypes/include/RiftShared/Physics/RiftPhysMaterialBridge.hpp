// File: RiftShared/Physics/RiftPhysMaterialBridge.hpp
#pragma once

#include "RiftMaterials.hpp"
#include "PhysicsWorld.hpp"

namespace RF::Physics {

    inline RPhysMaterial ToRPhysMaterial(const MaterialDesc& m) noexcept
    {
        RPhysMaterial out;
        out.mu_static = m.mu_static;
        out.mu_dynamic = m.mu_dynamic;
        out.restitution = m.restitution;
        return out;
    }

    inline RPhysMaterial ToRPhysMaterial(MaterialId id) noexcept
    {
        const MaterialDesc& m = MaterialTable::Instance().Get(id);
        return ToRPhysMaterial(m);
    }

} // namespace RF::Physics
