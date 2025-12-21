#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

#include "include/RiftShared/StableId.hpp"

namespace RiftCraft {

    using MaterialId = std::uint32_t;
    using PartId = std::uint64_t;

    inline constexpr MaterialId MaterialIdFromQualified(std::string_view q) noexcept {
        return RF::Fnv1a32(q); // "MAT:BAR_IRON"
    }
    inline constexpr MaterialId MaterialIdFromUnqualified(std::string_view tag) noexcept {
        return RF::Fnv1a32Join("MAT:", tag); // "BAR_IRON"
    }

    inline constexpr PartId PartIdFromQualified(std::string_view q) noexcept {
        return RF::Fnv1a64(q); // "PART:EDGECORE_FOO"
    }
    inline constexpr PartId PartIdFromUnqualified(std::string_view tag) noexcept {
        return RF::Fnv1a64Join("PART:", tag); // "EDGECORE_FOO"
    }

    struct IMaterialBank {
        virtual ~IMaterialBank() = default;
        virtual int  count(MaterialId) const = 0;
        virtual bool consume(MaterialId, int) = 0;
        virtual bool grant(MaterialId, int) = 0;
    };

    struct IParticleBank {
        virtual ~IParticleBank() = default;
        virtual int  count(const std::string& pid) const = 0; // "SOL","VER","GLA","RIF","VOI","VAE","UMB"
        virtual bool consume(const std::string& pid, int qty) = 0;
    };

    struct Gate { std::string station; int RL{ 1 }; };

    enum class Status : std::uint8_t {
        OK = 0, UNKNOWN_RECIPE, FORBIDDEN_STATION, RL_FORBIDDEN, INSUFFICIENT_INPUT, BANK_ERROR
    };

    class Registry {
    public:
        Registry();
        ~Registry();
        Registry(Registry&&) noexcept;
        Registry& operator=(Registry&&) noexcept;

        Registry(const Registry&) = delete;
        Registry& operator=(const Registry&) = delete;

        void clear();
        std::uint64_t versionHash() const;
        void swapIn(Registry&&);

        std::optional<MaterialId> t3_riftforged_out(const std::vector<std::string>& coreParticles,
            int voidPlusUnits) const;

        std::optional<MaterialId> t4_bond_out(MaterialId base, MaterialId riftforged) const;

        std::optional<MaterialId> mix_out(const std::vector<MaterialId>& inBars,
            const std::string& catalyst) const;

        std::optional<PartId> fuse_part_out(PartId a, PartId b) const;

        bool loadFromJson(const std::string& bars_v1_path,
            const std::string& comp_fusion_path);

    private:
        struct Impl;
        Impl* impl_{ nullptr };
    };

    class Engine {
    public:
        explicit Engine(const Registry* R) : R_(R) {}

        Status craftT3(IMaterialBank& mb, IParticleBank& pb,
            const std::vector<std::string>& coreParticles,
            int voidPlusUnits, const Gate& g,
            MaterialId& out);

        Status craftT4(IMaterialBank& mb,
            MaterialId base, MaterialId rfe, const Gate& g,
            MaterialId& out);

        Status craftMix(IMaterialBank& mb,
            const std::vector<MaterialId>& inBars,
            const std::string& catalyst, const Gate& g,
            MaterialId& out);

        Status fusePart(PartId a, PartId b, const Gate& g, PartId& out);

    private:
        const Registry* R_{ nullptr };
    };

} // namespace RiftCraft
