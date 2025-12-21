// File: RiftInventory.hpp

#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <optional>
#include <shared_mutex>
#include <atomic>
#include <memory>

#include "include/RiftShared/StableId.hpp"

namespace RiftComponents {
    struct AssembleSpec;
    struct Assembled;
    class  ITriplets;
    class  IPartsCatalog;
    class  Engine;
}

namespace RiftInventory {

    using ItemId = std::uint64_t;  // runtime instance id
    using MatId = std::uint32_t;  // stable hashed material id
    using PartId = std::uint64_t;  // stable hashed part id
    using DefId = std::uint32_t;  // stable hashed def id

    inline MatId  MatIdFromStr(std::string_view s) { return (MatId)RF::Fnv1a32(s); }
    inline PartId PartIdFromStr(std::string_view s) { return (PartId)RF::Fnv1a64(s); }
    inline DefId  DefIdFromStr(std::string_view s) { return (DefId)RF::Fnv1a32(s); }

    enum class Kind : std::uint8_t {
        Material = 0,
        Component = 1,
        Equipment = 2,
        Consumable = 3,
        Blueprint = 4
    };

    struct ItemInstance {
        ItemId       iid{ 0 };
        Kind         kind{ Kind::Material };
        std::uint64_t ref_id{ 0 };   // MatId/PartId/DefId packed into u64
        std::uint32_t qty{ 1 };
        std::string   meta;          // equipment composition or other metadata
        std::uint32_t flags{ 0 };
    };

    struct DeltaRow {
        ItemId        iid{ 0 };
        std::uint64_t ref_id{ 0 };
        Kind          kind{ Kind::Material };
        std::uint32_t qty{ 0 };
    };

    struct Delta {
        std::vector<DeltaRow> added;
        std::vector<DeltaRow> removed;
        std::vector<DeltaRow> stacks;
    };

    enum class Status : std::uint8_t {
        OK = 0,
        NOT_FOUND,
        BAD_KIND,
        BAD_INPUT,
        INSUFFICIENT,
        LEVEL_FORBIDDEN,
        FAMILY_MISMATCH,
        FORM_FACTOR_MISMATCH,
        HANDEDNESS_MISMATCH,
        INTERNAL
    };

    class MaterialBankAdapter {
    public:
        virtual ~MaterialBankAdapter() = default;
        virtual std::uint32_t count(MatId m) const = 0;
        virtual bool consume(MatId m, std::uint32_t qty) = 0;
        virtual bool grant(MatId m, std::uint32_t qty) = 0;
    };

    class Inventory {
    public:
        Inventory(const RiftComponents::ITriplets* trip,
            const RiftComponents::IPartsCatalog* partsCat,
            const RiftComponents::Engine* compEngine);

        std::uint32_t countMaterial(MatId m) const;
        std::uint32_t countPart(PartId p) const;
        std::uint32_t countConsumable(DefId d) const;
        std::uint32_t countBlueprint(DefId d) const;

        bool          hasEquipment(ItemId iid) const;
        std::optional<ItemInstance> getEquipment(ItemId iid) const;

        void addMaterial(MatId m, std::uint32_t qty, Delta* d = nullptr);
        bool removeMaterial(MatId m, std::uint32_t qty, Delta* d = nullptr);

        void addPart(PartId p, std::uint32_t qty = 1, Delta* d = nullptr);
        bool removePart(PartId p, std::uint32_t qty = 1, Delta* d = nullptr);

        void addConsumable(DefId def, std::uint32_t qty, Delta* d = nullptr);
        bool useConsumable(DefId def, std::uint32_t qty, Delta* d = nullptr);

        void addBlueprint(DefId def, std::uint32_t qty, Delta* d = nullptr);
        bool removeBlueprint(DefId def, std::uint32_t qty, Delta* d = nullptr);

        std::pair<Status, std::optional<ItemId>>
            assemble(const std::string& klass, PartId core, PartId handling, PartId mod,
                int playerLevel, Delta* d = nullptr);

        std::pair<Status, std::optional<ItemId>>
            swapPart(ItemId equipIid, const std::string& slot, PartId newPart,
                int playerLevel, Delta* d = nullptr);

        Status dismantle(ItemId equipIid, Delta* d = nullptr);

        std::string toJson() const;
        bool        fromJson(const std::string&);

        std::unique_ptr<MaterialBankAdapter> makeMaterialBank();

        static ItemId NextIid();

    private:
        mutable std::shared_mutex mtx_;

        std::unordered_map<MatId, std::uint32_t> matStacks_;
        std::unordered_map<PartId, std::uint32_t> partStacks_;
        std::unordered_map<DefId, std::uint32_t> consStacks_;
        std::unordered_map<DefId, std::uint32_t> blueprintStacks_;

        std::unordered_map<ItemId, ItemInstance> equips_;

        const RiftComponents::ITriplets* trip_{ nullptr };
        const RiftComponents::IPartsCatalog* partsCat_{ nullptr };
        const RiftComponents::Engine* comp_{ nullptr };
    };

} // namespace RiftInventory
