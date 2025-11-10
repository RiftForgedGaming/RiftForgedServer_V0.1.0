#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <unordered_map>

namespace RiftCraft {

    using MaterialId = uint32_t;
    using PartId = uint64_t;

    // --- bank interfaces ---
    struct IMaterialBank {
        virtual ~IMaterialBank() = default;
        virtual int  count(MaterialId) const = 0;
        virtual bool consume(MaterialId, int) = 0;
        virtual bool grant(MaterialId, int) = 0;
    };

    struct IParticleBank {
        virtual ~IParticleBank() = default;
        virtual int  count(const std::string& pid) const = 0;     // "SOL","VER","GLA","RIF","VOI","VAE","UMB"
        virtual bool consume(const std::string& pid, int qty) = 0;
    };

    // --- gating ---
    struct Gate { std::string station; int RL{ 1 }; };

    // --- status ---
    enum class Status : uint8_t {
        OK = 0, UNKNOWN_RECIPE, FORBIDDEN_STATION, RL_FORBIDDEN, INSUFFICIENT_INPUT, BANK_ERROR
    };

    // --- registry (loaded from bars_v1.json + recipe_components_fusion_v1.json) ---
    class Registry {
    public:
        void clear(); uint64_t versionHash() const; void swapIn(Registry&&);

        // preview functions (return out id)
        std::optional<MaterialId> t3_riftforged_out(const std::vector<std::string>& coreParticles,
            int voidPlusUnits) const;

        std::optional<MaterialId> t4_bond_out(MaterialId base, MaterialId riftforged) const;

        std::optional<MaterialId> mix_out(const std::vector<MaterialId>& inBars,
            const std::string& catalyst) const; // T5/T6/T7 blocks

        std::optional<PartId> fuse_part_out(PartId a, PartId b) const; // from recipe_components_fusion_v1.json

        // loaders (JSON guarded by macro)
        bool loadFromJson(const std::string& bars_v1_path,
            const std::string& comp_fusion_path);

    private:
        // opaque maps for the recipes; details in cpp
        struct Impl; Impl* impl_{ nullptr };
    };

    // --- engine ---
    class Engine {
    public:
        explicit Engine(const Registry* R) : R_(R) {}

        // T3: core+void -> RiftForged Element/Resin
        Status craftT3(IMaterialBank& mb, IParticleBank& pb,
            const std::vector<std::string>& coreParticles,
            int voidPlusUnits, const Gate& g,
            MaterialId& out);

        // T4: base + RiftForged -> Alloy/Composite
        Status craftT4(IMaterialBank& mb,
            MaterialId base, MaterialId rfe, const Gate& g,
            MaterialId& out);

        // T5/T6/T7: mixes
        Status craftMix(IMaterialBank& mb,
            const std::vector<MaterialId>& inBars,
            const std::string& catalyst, const Gate& g,
            MaterialId& out);

        // deterministic component fusion (part->part)
        Status fusePart(PartId a, PartId b, const Gate& g, PartId& out);

    private:
        const Registry* R_;
    };

} // namespace RiftCraft
