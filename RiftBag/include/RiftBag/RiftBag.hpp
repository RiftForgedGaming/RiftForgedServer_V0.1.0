#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <atomic>

// Canonical stable hashing
#include "include/RiftShared/StableId.hpp"

namespace RiftBag {

    using DefId = std::uint32_t;   // e.g. StableId("BAR_IRON_T2")
    using ItemId = std::uint64_t;   // unique runtime instance id

    enum class Where : std::uint8_t {
        Grid = 0,
        Armor = 1,
        Weapon = 2,
        Materials = 3,
        Particles = 4,
        Active = 5
    };

    enum class Armor : std::uint8_t {
        Head = 0, Chest = 1, Legs = 2, Hands = 3, Feet = 4, COUNT = 5
    };

    enum class Hand : std::uint8_t { Left = 0, Right = 1 };
    enum class SetAB : std::uint8_t { A = 0, B = 1 };

    struct Item {
        ItemId      iid{ 0 };
        std::uint32_t def{ 0 };
        std::string meta;
    };

    struct Model {
        std::uint8_t                          gridCapacity{ 32 };
        std::vector<std::optional<Item>>      grid;

        std::array<std::optional<Item>, static_cast<std::size_t>(Armor::COUNT)> armor{};

        struct WeaponSet { std::optional<Item> left, right; };
        struct Loadout { std::array<WeaponSet, 2> sets; };
        std::array<Loadout, 4>                  loadouts{};

        std::unordered_map<std::uint32_t, std::uint64_t> materials;
        std::unordered_map<std::string, std::uint64_t>  particles;

        std::uint8_t  activeLoadout{ 0 };
        SetAB         activeSet{ SetAB::A };
    };

    struct DeltaRow {
        Where         where{};
        std::int32_t  slotIndex{ -1 };
        ItemId        iid{ 0 };
        std::uint32_t def{ 0 };
        std::uint64_t qty{ 0 };
        std::string   meta;
    };

    struct [[nodiscard]] Delta {
        std::vector<DeltaRow> rows;
        bool empty() const { return rows.empty(); }

        void add(Where w,
            std::int32_t slotIndex,
            ItemId iid = 0,
            std::uint32_t def = 0,
            std::uint64_t qty = 0,
            std::string meta = {}) {
            rows.push_back(DeltaRow{ w, slotIndex, iid, def, qty, std::move(meta) });
        }
    };

    struct IValidator {
        virtual ~IValidator() = default;
        virtual bool canPerformArmor(std::uint32_t def, Armor slot, int playerLevel, std::string* why) const = 0;
        virtual bool canPerformWeapon(std::uint32_t def, std::uint8_t loadout, SetAB set, Hand hand,
            int playerLevel, std::string* why) const = 0;
    };

    class Bag {
    public:
        using IidGen = std::uint64_t(*)();

        explicit Bag(Model initial = {}, const IValidator* validator = nullptr);

        void setIidGenerator(IidGen g);
        static std::uint64_t DefaultIid();

        const Model& view() const noexcept { return m_; }
        int   findGridSlotById(ItemId iid) const noexcept;
        bool  hasInGrid(ItemId iid) const noexcept;
        bool  hasInEquip(ItemId iid) const noexcept;
        bool  hasItem(ItemId iid) const noexcept { return hasInGrid(iid) || hasInEquip(iid); }

        std::optional<Delta> addToGrid(std::uint32_t def, std::string_view meta = {}, std::uint32_t* outSlot = nullptr);
        std::optional<Delta> moveGrid(std::uint32_t from, std::int32_t to);
        std::optional<Delta> removeFromGrid(ItemId iid);
        std::optional<Delta> resizeGrid(std::uint8_t newCapacity);

        struct EquipResult { std::optional<Delta> delta; std::string error; };

        [[nodiscard]] EquipResult        equipArmor(Armor slot, ItemId gridItemIid, int playerLevel);
        [[nodiscard]] std::optional<Delta> unequipArmor(Armor slot, std::optional<std::uint32_t> toGrid = std::nullopt);

        [[nodiscard]] EquipResult        equipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
            ItemId gridItemIid, int playerLevel);
        [[nodiscard]] std::optional<Delta> unequipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
            std::optional<std::uint32_t> toGrid = std::nullopt);

        [[nodiscard]] std::optional<Delta> setActive(std::uint8_t loadout, SetAB set);

    private:
        void enforceGridInvariant();
        int  firstFreeGrid() const noexcept;

        void putGrid(std::uint32_t slot, Item it, Delta& d);
        void clearGrid(std::uint32_t slot, Delta& d);

        static std::uint32_t packWeaponKey(std::uint8_t loadout, SetAB set, Hand hand) noexcept {
            return (std::uint32_t(loadout) << 16)
                | (std::uint32_t(static_cast<std::uint8_t>(set)) << 8)
                | (std::uint32_t(static_cast<std::uint8_t>(hand)));
        }

    private:
        Model           m_{};
        const IValidator* gate_{ nullptr };
        IidGen          nextIid_{ &Bag::DefaultIid };
    };

} // namespace RiftBag
