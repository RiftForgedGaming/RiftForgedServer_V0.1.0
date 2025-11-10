// SPDX-License-Identifier: MIT
// File: include/RiftBag/RiftBag.hpp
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

namespace RiftBag {

    // ---- Stable ids ------------------------------------------------------------

    inline constexpr std::uint32_t StableId(std::string_view s) noexcept {
        std::uint32_t h = 2166136261u;
        for (unsigned char c : s) {
            h ^= c;
            h *= 16777619u;
        }
        return h;
    }

    // ---- Core types ------------------------------------------------------------

    using DefId = std::uint32_t;   // e.g. StableId("BAR_IRON_T2")
    using ItemId = std::uint64_t;   // unique runtime instance id

    enum class Where : std::uint8_t {   // where a change happened (for deltas)
        Grid = 0,
        Armor = 1,
        Weapon = 2,
        Materials = 3,
        Particles = 4,
        // pure state change (active loadout/set) – not a physical item
        Active = 5
    };

    enum class Armor : std::uint8_t {   // fixed equipment slots
        Head = 0, Chest = 1, Legs = 2, Hands = 3, Feet = 4, COUNT = 5
    };
    enum class Hand : std::uint8_t {   // weapon hand
        Left = 0, Right = 1,            // if you prefer “Main/Off”, map Left→Main, Right→Off
    };
    enum class SetAB : std::uint8_t { A = 0, B = 1 };

    // A single physical item instance
    struct Item {
        ItemId        iid{ 0 };            // unique per-instance
        std::uint32_t def{ 0 };            // definition id (StableId("..."))
        std::string   meta;               // server-only JSON or metadata blob
    };

    // All persisted per-character inventory/equipment/counters
    struct Model {
        // 1) Grid (one item per slot)
        std::uint8_t                          gridCapacity{ 32 }; // allows 32→50/64 later
        std::vector<std::optional<Item>>      grid;                // size == gridCapacity

        // 2) Armor (fixed slots)
        std::array<std::optional<Item>, static_cast<std::size_t>(Armor::COUNT)> armor{ };

        // 3) Loadouts: 4 loadouts, each with A/B sets, each set has Left/Right (aka main/off)
        struct WeaponSet { std::optional<Item> left, right; };
        struct Loadout { std::array<WeaponSet, 2> sets; /* [0]=A, [1]=B */ };
        std::array<Loadout, 4>                  loadouts{ };

        // 4) Stackable materials/particles
        std::unordered_map<std::uint32_t, std::uint64_t> materials;  // key: DefId
        std::unordered_map<std::string, std::uint64_t>  particles;  // key: tag, e.g. "VOI"

        // 5) Pure state (no items moved)
        std::uint8_t  activeLoadout{ 0 };   // 0..3
        SetAB         activeSet{ SetAB::A };
    };

    // One recorded change (sufficient to drive your S2C InventorySummary / SQL delta)
    struct DeltaRow {
        Where         where{ };           // where the change happened
        std::int32_t  slotIndex{ -1 };    // grid idx; or armor slot idx; or (loadout<<16 | set<<8 | hand)
        ItemId        iid{ 0 };         // item instance id (0 if clearing)
        std::uint32_t def{ 0 };         // definition (when placing an item)
        std::uint64_t qty{ 0 };         // for counters, or 1 when placing item, 0 when clearing slot
        std::string   meta;                // optional per-item metadata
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

    // Validation hook – implemented by your game logic (RiftComponents / class system).
    struct IValidator {
        virtual ~IValidator() = default;
        virtual bool canPerformArmor(std::uint32_t def, Armor slot, int playerLevel, std::string* why) const = 0;
        virtual bool canPerformWeapon(std::uint32_t def, std::uint8_t loadout, SetAB set, Hand hand,
            int          playerLevel, std::string* why) const = 0;
    };

    // Core domain object for inventory/equipment (no UI/network).
    class Bag {
    public:
        using IidGen = std::uint64_t(*)();

        explicit Bag(Model initial = {}, const IValidator* validator = nullptr);

        void setIidGenerator(IidGen g);
        static std::uint64_t DefaultIid();

        // ---- queries ----
        const Model& view() const noexcept { return m_; }
        int   findGridSlotById(ItemId iid) const noexcept;   // -1 if not present in grid
        bool  hasInGrid(ItemId iid) const noexcept;
        bool  hasInEquip(ItemId iid) const noexcept;
        bool  hasItem(ItemId iid) const noexcept { return hasInGrid(iid) || hasInEquip(iid); }

        // ---- grid ops ----
        std::optional<Delta> addToGrid(std::uint32_t def, std::string_view meta = {}, std::uint32_t* outSlot = nullptr);
        std::optional<Delta> moveGrid(std::uint32_t from, std::int32_t to);
        std::optional<Delta> removeFromGrid(ItemId iid);
        std::optional<Delta> resizeGrid(std::uint8_t newCapacity);

        // ---- armor ----
        struct EquipResult { std::optional<Delta> delta; std::string error; };

        // Move from grid (by iid) into armor slot; optionally swap displaced armor to a free grid slot.
        [[nodiscard]] EquipResult    equipArmor(Armor slot, ItemId gridItemIid, int playerLevel);
        [[nodiscard]] std::optional<Delta> unequipArmor(Armor slot, std::optional<std::uint32_t> toGrid = std::nullopt);

        // ---- weapons (4 loadouts × 2 hands) ----
        [[nodiscard]] EquipResult    equipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
            ItemId gridItemIid, int playerLevel);
        [[nodiscard]] std::optional<Delta> unequipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
            std::optional<std::uint32_t> toGrid = std::nullopt);

        // ---- active selection (pure state) ----
        [[nodiscard]] std::optional<Delta> setActive(std::uint8_t loadout, SetAB set);

    private:
        int  firstFreeGrid() const noexcept;
        void putGrid(std::uint32_t slot, Item it, Delta& d);
        void clearGrid(std::uint32_t slot, Delta& d);
        static std::uint32_t packWeaponKey(std::uint8_t loadout, SetAB set, Hand hand) noexcept {
            return (std::uint32_t(loadout) << 16)
                | (std::uint32_t(static_cast<std::uint8_t>(set)) << 8)
                | (std::uint32_t(static_cast<std::uint8_t>(hand)));
        }

    private:
        Model                 m_{};
        const IValidator* gate_{ nullptr };
        IidGen                nextIid_{ &Bag::DefaultIid };
    };

} // namespace RiftBag
