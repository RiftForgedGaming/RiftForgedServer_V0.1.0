// File: RiftShared/Physics/RiftMaterials.hpp
#pragma once

#include <array>
#include <cstdint>
#include <cstddef>


namespace RF::Physics {

    enum class MaterialId : std::uint16_t
    {
        Default = 0,
        Player,
        Enemy,
        Terrain,
        Projectile,
        Ice,
        Rubber,
        Metal,
        Wood,
        Water,

        Count
    };

    inline constexpr std::size_t ToIndex(MaterialId id) noexcept
    {
        return static_cast<std::size_t>(id);
    }

    inline constexpr std::size_t kMaterialCount =
        static_cast<std::size_t>(MaterialId::Count);

    struct MaterialDesc
    {
        float mu_static = 0.9f;
        float mu_dynamic = 0.7f;
        float restitution = 0.05f;
        std::uint32_t flags = 0;
    };

    class MaterialTable
    {
    public:
        static MaterialTable& Instance() noexcept;

        const MaterialDesc& Get(MaterialId id) const noexcept;
        void Set(MaterialId id, const MaterialDesc& desc) noexcept;

    private:
        MaterialTable() noexcept;

        std::array<MaterialDesc, kMaterialCount> m_descs;
    };

} // namespace RF::Physics
