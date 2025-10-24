// inventory.hpp
#pragma once
#include <vector>
#include <unordered_map>
#include <shared_mutex>
#include <optional>
#include <cstdint>
#include <array>
#include "item_types.hpp"
#include "item_defs.hpp"
#include "item_instance.hpp"
#include "equipment.hpp"

namespace RF::Inv {

    // Alpha: in-memory defs
    class ItemDefRegistry {
    public:
        const ItemDef* get(ItemDefId id) const;
        void upsert(ItemDef def);
    private:
        std::unordered_map<ItemDefId, ItemDef> defs_;
    };

    // Character-bounded inventory
    class Inventory {
    public:
        static constexpr uint32_t MAX_LOADOUTS = 3;

        explicit Inventory(AccountId acc, CharacterId cid);

        // Items (bag)
        ItemId add(const ItemInstance& it);     // returns iid (assigned if 0)
        bool   remove(ItemId iid, uint32_t qty = UINT32_MAX);
        ItemInstance* find(ItemId iid);
        const ItemInstance* find(ItemId iid) const;
        const std::vector<ItemInstance>& items() const { return items_; }

        // Functional armor & accessories
        bool equipArmor(ItemId iid, Slot toSlot, const ItemDefRegistry& reg);
        std::optional<ItemInstance> unequipArmor(Slot fromSlot);
        const EquipmentSet& equipment() const { return equip_; }

        // Cosmetics
        bool equipCosmetic(ItemId iid, CosmeticSlot slot, const ItemDefRegistry& reg);
        std::optional<ItemInstance> unequipCosmetic(CosmeticSlot slot);
        const CosmeticSet& cosmetics() const { return cosmetics_; }

        // Weapon loadouts
        bool assignWeaponToLoadout(ItemId iid, uint32_t loadoutIdx, bool toSetB, WeaponHand hand, const ItemDefRegistry& reg);
        std::optional<ItemInstance> removeWeaponFromLoadout(uint32_t loadoutIdx, bool fromSetB, WeaponHand hand);

        // Activate loadout / quick swap A<->B (only if both sets are fixed)
        bool setActiveLoadout(uint32_t loadoutIdx);
        bool quickSwapActiveSet(const ItemDefRegistry& reg); // toggles A<->B if both fixed
        uint32_t activeLoadout() const { return activeLoadout_; }
        bool     activeIsSetB() const { return activeSetB_; }
        const Loadout& getLoadout(uint32_t idx) const { return loadouts_[idx]; }

        // Derived stats (base + armor + active weapon set)
        CoreStats derivedStats(const CoreStats& base, const ItemDefRegistry& reg) const;

        // Consumables
        struct PotionEffect { float hp{ 0.f }; float will{ 0.f }; };
        bool usePotion(ConsumableKind kind, const ItemDefRegistry& reg, PotionEffect& outEffect);

        // Snapshot (alpha wire; versioned)
        void serialize(std::vector<uint8_t>& out) const;
        bool deserialize(const uint8_t* data, size_t len);

        AccountId   account()   const { return acc_; }
        CharacterId character() const { return chr_; }

    private:
        ItemId nextIid_unsafe() { return ++lastIid_; }

        // Validation helpers
        bool   slotAcceptsArmor(const ItemInstance& it, Slot s, const ItemDefRegistry& reg) const;
        bool   isWeapon(const ItemInstance& it, const ItemDefRegistry& reg, const ItemDef** outDef = nullptr) const;

        // Internal: place weapon into a particular set
        bool placeWeapon(WeaponSet& ws, const ItemInstance& it, const ItemDef& def, WeaponHand hand);
        void clearWeapon(WeaponSet& ws, WeaponHand hand);

    private:
        AccountId   acc_{};
        CharacterId chr_{};
        mutable std::shared_mutex mtx_;
        std::vector<ItemInstance> items_;
        EquipmentSet              equip_;
        CosmeticSet               cosmetics_;
        std::array<Loadout, MAX_LOADOUTS> loadouts_{};
        uint32_t                  activeLoadout_{ 0 }; // 0..2
        bool                      activeSetB_{ false }; // false=A, true=B
        ItemId                    lastIid_{ 0 };
    };

    // Alpha stub persistence façade (no-op in memory). Replace with SQLServer impl later.
    struct InventoryStorage {
        virtual ~InventoryStorage() = default;
        virtual bool load(AccountId acc, CharacterId chr, Inventory& inv, const ItemDefRegistry& reg) = 0;
        virtual bool save(const Inventory& inv) = 0;
    };

    // In-memory stub
    class MemoryStorage final : public InventoryStorage {
    public:
        bool load(AccountId acc, CharacterId chr, Inventory& inv, const ItemDefRegistry& reg) override;
        bool save(const Inventory& inv) override;
    private:
        struct Key { AccountId acc; CharacterId chr; };
        struct KeyHash {
            size_t operator()(const Key& k) const { return std::hash<uint64_t>{}(k.acc) ^ (std::hash<uint64_t>{}(k.chr) << 1); }
        };
        struct KeyEq {
            bool operator()(const Key& a, const Key& b) const { return a.acc == b.acc && a.chr == b.chr; }
        };
        std::unordered_map<Key, std::vector<uint8_t>, KeyHash, KeyEq> blobs_;
    };

} // namespace RF::Inv
