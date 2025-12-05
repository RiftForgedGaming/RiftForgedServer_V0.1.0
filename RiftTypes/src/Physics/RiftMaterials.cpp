// File: RiftShared/Physics/RiftMaterials.cpp

#include "pch.h"
#include "../../include/Riftshared/Physics/RiftMaterials.hpp"

namespace RF::Physics {

    MaterialTable& MaterialTable::Instance() noexcept
    {
        static MaterialTable s_instance;
        return s_instance;
    }

    MaterialTable::MaterialTable() noexcept
    {
        // Default – generic solid
        m_descs[ToIndex(MaterialId::Default)] = MaterialDesc{
            0.9f,   // mu_static
            0.7f,   // mu_dynamic
            0.05f,  // restitution
            0u
        };

        // Player – grippy feet
        m_descs[ToIndex(MaterialId::Player)] = MaterialDesc{
            1.0f,
            0.8f,
            0.0f,
            0u
        };

        // Enemy – same as player for now
        m_descs[ToIndex(MaterialId::Enemy)] = MaterialDesc{
            1.0f,
            0.8f,
            0.0f,
            0u
        };

        // Terrain – rock/ground
        m_descs[ToIndex(MaterialId::Terrain)] = MaterialDesc{
            0.9f,
            0.7f,
            0.02f,
            0u
        };

        // Projectile – low friction, some bounce for ricochet
        m_descs[ToIndex(MaterialId::Projectile)] = MaterialDesc{
            0.2f,
            0.1f,
            0.6f,
            0u
        };

        // Ice – very slippery
        m_descs[ToIndex(MaterialId::Ice)] = MaterialDesc{
            0.02f,
            0.01f,
            0.0f,
            0u
        };

        // Rubber – sticky and bouncy
        m_descs[ToIndex(MaterialId::Rubber)] = MaterialDesc{
            1.1f,
            1.0f,
            0.8f,
            0u
        };

        // Metal – moderate friction, some bounce
        m_descs[ToIndex(MaterialId::Metal)] = MaterialDesc{
            0.6f,
            0.5f,
            0.4f,
            0u
        };

        // Wood – medium friction, low bounce
        m_descs[ToIndex(MaterialId::Wood)] = MaterialDesc{
            0.7f,
            0.5f,
            0.1f,
            0u
        };

        // Water – “soft”, almost frictionless for contacts
        m_descs[ToIndex(MaterialId::Water)] = MaterialDesc{
            0.05f,
            0.03f,
            0.0f,
            0u
        };
    }

    const MaterialDesc& MaterialTable::Get(MaterialId id) const noexcept
    {
        return m_descs[ToIndex(id)];
    }

    void MaterialTable::Set(MaterialId id, const MaterialDesc& desc) noexcept
    {
        m_descs[ToIndex(id)] = desc;
    }

} // namespace RF::Physics
