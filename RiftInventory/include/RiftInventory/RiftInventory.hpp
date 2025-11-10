    #pragma once
    #include <cstdint>
    #include <string>
    #include <vector>
    #include <unordered_map>
    #include <optional>
    #include <shared_mutex>
    #include <atomic>

    namespace RiftComponents {
        struct AssembleSpec;
        struct Assembled;
        class  ITriplets;
        class  IPartsCatalog;
        class  Engine;
    }

    namespace RiftInventory {

        // ------------------ ID types ------------------
        using ItemId = uint64_t;   // runtime instance id
        using MatId = uint32_t;   // materials (elements/ores/bars/planks/resins…)
        using PartId = uint64_t;   // component parts (3-slot pieces)
        using DefId = uint32_t;   // consumables / blueprints

        inline MatId MatIdFromStr(const std::string& s) { return (MatId)std::hash<std::string>{}(s); }
        inline PartId PartIdFromStr(const std::string& s) { return (PartId)std::hash<std::string>{}(s); }
        inline DefId  DefIdFromStr(const std::string& s) { return (DefId)std::hash<std::string>{}(s); }

        // ------------------ Kinds ------------------
        enum class Kind : uint8_t { Material = 0, Component = 1, Equipment = 2, Consumable = 3, Blueprint = 4 };

        // ------------------ ItemInstance ------------------
        struct ItemInstance {
            ItemId      iid{ 0 };
            Kind        kind{ Kind::Material };
            uint32_t    ref_id{ 0 };      // MatId (Material) / PartId (Component) / DefId (Consumable/Blueprint); 0 for Equipment
            uint32_t    qty{ 1 };         // stack size for Materials/Consumables; Components/Equipment = 1
            std::string meta_json;      // Equipment composition, flags, etc.
            uint32_t    flags{ 0 };
        };

        // ------------------ Deltas ------------------
        struct DeltaRow {
            ItemId   iid{ 0 };
            uint32_t ref_id{ 0 };
            Kind     kind{ Kind::Material };
            uint32_t qty{ 0 };
        };

        struct Delta {
            std::vector<DeltaRow> added;
            std::vector<DeltaRow> removed;
            std::vector<DeltaRow> stacks;
        };

        // ------------------ Status ------------------
        enum class Status : uint8_t {
            OK = 0, NOT_FOUND, BAD_KIND, BAD_INPUT, INSUFFICIENT, LEVEL_FORBIDDEN,
            FAMILY_MISMATCH, FORM_FACTOR_MISMATCH, HANDEDNESS_MISMATCH, INTERNAL
        };

        // forward decl only; defined in .cpp (so we don’t need to include RiftElements/RiftCraft here)
        class MaterialBankAdapter;

        // ------------------ Inventory ------------------
        class Inventory {
        public:
            Inventory(const RiftComponents::ITriplets* trip,
                const RiftComponents::IPartsCatalog* partsCat,
                const RiftComponents::Engine* compEngine);

            // ---- queries ----
            uint32_t countMaterial(MatId m) const;
            uint32_t countPart(PartId p) const;
            bool     hasEquipment(ItemId iid) const;

            // ---- mutations: materials / parts ----
            void addMaterial(MatId m, uint32_t qty, Delta* d = nullptr);
            bool removeMaterial(MatId m, uint32_t qty, Delta* d = nullptr);

            void addPart(PartId p, Delta* d = nullptr);
            bool removePart(PartId p, Delta* d = nullptr);

            // ---- equipment lifecycle ----
            std::pair<Status, std::optional<ItemId>>
                assemble(const std::string& klass, PartId core, PartId handling, PartId mod,
                    int playerLevel, Delta* d = nullptr);

            std::pair<Status, std::optional<ItemId>>
                swapPart(ItemId equipIid, const std::string& slot, PartId newPart,
                    int playerLevel, Delta* d = nullptr);

            Status dismantle(ItemId equipIid, Delta* d = nullptr);

            // ---- consumables / blueprints ----
            void addConsumable(DefId def, uint32_t qty, Delta* d = nullptr);
            bool useConsumable(DefId def, uint32_t qty, Delta* d = nullptr);
            void addBlueprint(DefId def, uint32_t qty, Delta* d = nullptr);
            bool removeBlueprint(DefId def, uint32_t qty, Delta* d = nullptr);

            // ---- serialization (optional; can be #ifdef’d) ----
            std::string toJson() const;
            bool        fromJson(const std::string&);

            // ---- adapters for craft libs ----
            MaterialBankAdapter makeMaterialBank();

            static ItemId NextIid();

        private:
            mutable std::shared_mutex mtx_;

            // stacks
            std::unordered_map<MatId, uint32_t>  matStacks_;     // materials (including “elements”, ores, bars…)
            std::unordered_map<DefId, uint32_t>  consStacks_;    // consumables
            std::unordered_map<DefId, uint32_t>  blueprintStacks_;
            std::unordered_map<PartId, uint32_t>  partStacks_;

            // equipment instances
            std::unordered_map<ItemId, ItemInstance> equips_;

            // dependencies (read-only)
            const RiftComponents::ITriplets* trip_;
            const RiftComponents::IPartsCatalog* partsCat_;
            const RiftComponents::Engine* comp_;
        };

    } // namespace RiftInventory
