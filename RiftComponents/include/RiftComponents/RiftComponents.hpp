#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <unordered_map>

namespace RiftComponents {
    using ItemId = uint64_t;         // assembled item id
    using PartId = uint64_t;         // component id (from parts_catalog_v1.json)

    struct PartInfo {
        PartId      id;
        std::string family;          // EdgeCore, Grip, Guard, ...
        std::string form_factor;     // Light/Medium/aHeavy
        std::string handed;          // "", 1H, 2H
        uint8_t     tier;            // 0..7 (T0 for “Will” parts)
        int         req_level;
        std::vector<std::string> type_tags;
        std::vector<std::string> resonance_tags;

        std::string name;
    };

    struct TripletSlot { std::string slot; std::string family; };
    struct TripletSpec {
        std::string        klass;    // BladeWeapon, Chest, ...
        TripletSlot        parts[3]; // CORE/HANDLING/MODIFIER
        float              wCore{ 0.5f }, wHandling{ 0.3f }, wMod{ 0.2f };
    };

    struct AssembleSpec {
        std::string klass;           // equipment class
        PartId core, handling, mod;
    };

    struct Assembled {
        ItemId               iid;    // new item id
        uint8_t              tier;   // weighted tier
        std::string          klass;
        PartId               core, handling, mod;
    };

    class IPartsCatalog {
    public:
        virtual ~IPartsCatalog() = default;
        virtual std::optional<PartInfo> get(PartId) const = 0;
    };

    class ITriplets {
    public:
        virtual ~ITriplets() = default;
        virtual std::optional<TripletSpec> get(const std::string& klass) const = 0;
    };

    enum class Status : uint8_t {
        OK = 0, UNKNOWN_CLASS, MISSING_PART, FAMILY_MISMATCH, FORM_FACTOR_MISMATCH,
        HANDEDNESS_MISMATCH, LEVEL_FORBIDDEN
    };

    class Engine {
    public:
        Engine(const ITriplets* trip, const IPartsCatalog* cat)
            : trip_(trip), cat_(cat) {
        }

        // dry-run for UI
        std::pair<Status, std::optional<uint8_t>> previewTier(const AssembleSpec&) const;

        // full validate + assemble
        std::pair<Status, std::optional<Assembled>> assemble(const AssembleSpec&, int playerLevel) const;

        // swap: replace one slot and recompute tier (iid generation left to caller if desired)
        std::pair<Status, std::optional<Assembled>> swapPart(const Assembled& current,
            const std::string& slot, PartId newPart,
            int playerLevel) const;

    private:
        const ITriplets* trip_;
        const IPartsCatalog* cat_;
    };

} // namespace RiftComponents
