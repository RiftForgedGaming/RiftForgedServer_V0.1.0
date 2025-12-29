// File: include/RiftComponents/RiftComponents.hpp
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <unordered_map>
#include <string_view>

#include "include/RiftShared/StableId.hpp"

namespace RiftComponents {
    using ItemId = std::uint64_t;   // assembled item id (deterministic blueprint id)
    using PartId = std::uint64_t;   // component id (from parts_catalog_v1.json)

    inline constexpr PartId PartIdFromUnqualified(std::string_view tag) noexcept {
        return RF::Fnv1a64Join("PART:", tag);
    }
    inline constexpr PartId PartIdFromQualified(std::string_view qualifiedTag) noexcept {
        return RF::Fnv1a64(qualifiedTag); // e.g. "PART:EDGECORE_FOO"
    }

    struct PartInfo {
        PartId      id{ 0 };
        std::string family;
        std::string form_factor;
        std::string handed;
        std::uint8_t tier{ 0 };
        int         req_level{ 1 };
        std::vector<std::string> type_tags;
        std::vector<std::string> resonance_tags;
        std::string name;
    };

    struct TripletSlot { std::string slot; std::string family; };
    struct TripletSpec {
        std::string        klass;
        TripletSlot        parts[3];
        float              wCore{ 0.5f }, wHandling{ 0.3f }, wMod{ 0.2f };
    };

    struct AssembleSpec {
        std::string klass;
        PartId core{ 0 }, handling{ 0 }, mod{ 0 };
    };

    struct Assembled {
        ItemId               iid{ 0 };
        std::uint8_t          tier{ 0 };
        std::string          klass;
        PartId               core{ 0 }, handling{ 0 }, mod{ 0 };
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

    enum class Status : std::uint8_t {
        OK = 0, UNKNOWN_CLASS, MISSING_PART, FAMILY_MISMATCH, FORM_FACTOR_MISMATCH,
        HANDEDNESS_MISMATCH, LEVEL_FORBIDDEN
    };

    class Engine {
    public:
        Engine(const ITriplets* trip, const IPartsCatalog* cat)
            : trip_(trip), cat_(cat) {
        }

        std::pair<Status, std::optional<std::uint8_t>> previewTier(const AssembleSpec&) const;
        std::pair<Status, std::optional<Assembled>> assemble(const AssembleSpec&, int playerLevel) const;
        std::pair<Status, std::optional<Assembled>> swapPart(const Assembled& current,
            const std::string& slot, PartId newPart,
            int playerLevel) const;

    private:
        const ITriplets* trip_{ nullptr };
        const IPartsCatalog* cat_{ nullptr };
    };

} // namespace RiftComponents
