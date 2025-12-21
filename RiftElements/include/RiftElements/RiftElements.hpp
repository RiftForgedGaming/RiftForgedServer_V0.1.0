// File: RiftElements/include/RiftElements/RiftElements.hpp

#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <shared_mutex>
#include <optional>
#include "include/RiftShared/StableId.hpp"

namespace RiftElements {

    // ---------------- ids & enums ----------------
    using ElementId = uint32_t;  // produced by RiftParticles
    using MaterialId = uint32_t;  // ore/organic/bar/plank/resin ids

    enum class MaterialKind : uint8_t { Element = 0, Ore, Organic, Bar, Plank, Resin };

    enum class Catalyst : uint8_t { SOL = 0, VER = 1, GLA = 2, RIF = 3 }; // core only

    // ---------------- defs ----------------
    struct MaterialDef {
        MaterialId             id{ 0 };
        std::string            name;
        MaterialKind           kind{ MaterialKind::Element };
        uint8_t                tier{ 0 };           // 2 for Ores/Organics/Bars/Planks/Resins here
        std::vector<std::string> type_tags;       // Weapon/Armor/Consumable/Structural/Resonant/Organic
    };

    struct T2MatterRecipe {       // Element+Element(same) + catalyst -> Ore|Organic
        ElementId   in_element;   // both inputs must match this
        Catalyst    catalyst;     // SOL/VER/GLA/RIF
        MaterialId  out_id;       // Ore or OrganicMass id
    };

    struct T2RefineRecipe {       // Ore+Ore (+ Solar) -> Bar OR Organic+Organic (+ Verdant) -> Plank/Resin
        MaterialId  in_a;         // ore or organic id (recipes expect same kind both sides)
        MaterialId  in_b;
        Catalyst    catalyst;     // SOL for Ore, VER for Organic
        MaterialId  out_id;       // Bar/Plank/Resin
    };

    // ---------------- registry ----------------
    class Registry {
    public:
        void clear();

        // Add defs
        void addMaterialDef(const MaterialDef& d);
        // Add recipes
        void addMatterRecipe(const T2MatterRecipe& r);
        void addRefineRecipe(const T2RefineRecipe& r);

        // Lookups
        const MaterialDef* get(MaterialId id) const;
        std::optional<MaterialId> matterOut(ElementId e, Catalyst c) const;                              // T2.FUSION
        std::optional<MaterialId> refineOut(MaterialId a, MaterialId b, Catalyst c) const;               // T2.REFINE

        // meta
        uint64_t versionHash() const;
        void swapIn(Registry&& other);

    private:
        std::unordered_map<MaterialId, MaterialDef> materials_;
        // key: (elementId<<8)|catalyst
        std::unordered_map<uint64_t, MaterialId> matter_;
        // key: (min(a,b)<<32)^(max(a,b)<<8)|catalyst
        std::unordered_map<uint64_t, MaterialId> refine_;

        mutable std::shared_mutex mtx_;
        uint64_t ver_{ 0 };
    };

    // ---------------- external bank & gates ----------------
    struct IMaterialBank {
        virtual ~IMaterialBank() = default;
        // Elements
        virtual int  countElement(ElementId e) const = 0;
        virtual bool consumeElement(ElementId e, int qty) = 0;
        // Materials (ore/organic/bar/plank/resin)
        virtual int  countMaterial(MaterialId m) const = 0;
        virtual bool consumeMaterial(MaterialId m, int qty) = 0;
        virtual bool grantMaterial(MaterialId m, int qty) = 0; // produce
    };

    struct GateContext {
        std::string station;  // "SMELT","FORGE"
        int         resonanceLevel{ 1 };
    };

    enum class Status : uint8_t {
        OK = 0, UNKNOWN_RECIPE, WRONG_CATALYST, BAD_INPUTS,
        INSUFFICIENT_INPUT, STATION_FORBIDDEN, RL_FORBIDDEN, BANK_ERROR
    };

    // ---------------- engine ----------------
    class Engine {
    public:
        explicit Engine(const Registry* r) : reg_(r) {}

        // Preview (no consume)
        std::pair<Status, std::optional<MaterialId>>
            previewMatter(ElementId elem, Catalyst cat, const GateContext& g) const;

        std::pair<Status, std::optional<MaterialId>>
            previewRefine(MaterialId a, MaterialId b, Catalyst cat, const GateContext& g) const;

        // Execute (consume inputs, grant output)
        Status fuseElementToMatter(IMaterialBank& bank, ElementId elem, Catalyst cat,
            const GateContext& g, int costPerUnitElem,
            MaterialId& out);

        Status refineToStock(IMaterialBank& bank, MaterialId a, MaterialId b, Catalyst cat,
            const GateContext& g, int costPerUnitEach,
            MaterialId& out);

    private:
        const Registry* reg_{ nullptr };
    };

    // -------- optional JSON loaders (compile-time) --------
    bool LoadT2FromJson(Registry& reg,
        const std::string& elements_v1_json_path,
        const std::string& bars_v1_json_path);

} // namespace RiftElements
