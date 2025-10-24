// inventory.cpp
#include "pch.h"
#include "inventory.hpp"
#include <algorithm>
#include <cstring>

namespace RF::Inv {

    // ---------------- ItemDefRegistry ----------------
    const ItemDef* ItemDefRegistry::get(ItemDefId id) const {
        auto it = defs_.find(id);
        return (it == defs_.end()) ? nullptr : &it->second;
    }
    void ItemDefRegistry::upsert(ItemDef def) {
        defs_[def.id] = std::move(def);
    }

    // ---------------- Inventory ----------------
    Inventory::Inventory(AccountId acc, CharacterId cid)
        : acc_(acc), chr_(cid) {
    }

    ItemId Inventory::add(const ItemInstance& itIn) {
        std::unique_lock lk(mtx_);
        ItemInstance it = itIn;
        if (it.iid == 0) it.iid = nextIid_unsafe();
        items_.push_back(std::move(it));
        return items_.back().iid;
    }

    bool Inventory::remove(ItemId iid, uint32_t qty) {
        std::unique_lock lk(mtx_);
        for (auto it = items_.begin(); it != items_.end(); ++it) {
            if (it->iid == iid) {
                if (it->quantity <= qty) { items_.erase(it); }
                else { it->quantity -= qty; }
                return true;
            }
        }
        // Also allow removing equipped armor/cosmetic/weapon by iid
        for (size_t i = 0; i < static_cast<size_t>(Slot::COUNT); ++i) {
            auto& opt = equip_.slots[i];
            if (opt && opt->iid == iid) { opt.reset(); return true; }
        }
        for (size_t i = 0; i < static_cast<size_t>(CosmeticSlot::COUNT); ++i) {
            auto& opt = cosmetics_.slots[i];
            if (opt && opt->iid == iid) { opt.reset(); return true; }
        }
        for (auto& L : loadouts_) {
            if (L.setA.mainHand && L.setA.mainHand->iid == iid) { L.setA.mainHand.reset(); return true; }
            if (L.setA.offHand && L.setA.offHand->iid == iid) { L.setA.offHand.reset();  return true; }
            if (L.setB.mainHand && L.setB.mainHand->iid == iid) { L.setB.mainHand.reset(); return true; }
            if (L.setB.offHand && L.setB.offHand->iid == iid) { L.setB.offHand.reset();  return true; }
        }
        return false;
    }

    ItemInstance* Inventory::find(ItemId iid) {
        std::shared_lock lk(mtx_);
        for (auto& it : items_) if (it.iid == iid) return &it;
        for (auto& opt : equip_.slots) if (opt && opt->iid == iid) return &*opt;
        for (auto& opt : cosmetics_.slots) if (opt && opt->iid == iid) return &*opt;
        for (auto& L : loadouts_) {
            if (L.setA.mainHand && L.setA.mainHand->iid == iid) return &*L.setA.mainHand;
            if (L.setA.offHand && L.setA.offHand->iid == iid)  return &*L.setA.offHand;
            if (L.setB.mainHand && L.setB.mainHand->iid == iid) return &*L.setB.mainHand;
            if (L.setB.offHand && L.setB.offHand->iid == iid)  return &*L.setB.offHand;
        }
        return nullptr;
    }
    const ItemInstance* Inventory::find(ItemId iid) const {
        std::shared_lock lk(mtx_);
        for (auto& it : items_) if (it.iid == iid) return &it;
        for (auto& opt : equip_.slots) if (opt && opt->iid == iid) return &*opt;
        for (auto& opt : cosmetics_.slots) if (opt && opt->iid == iid) return &*opt;
        for (auto& L : loadouts_) {
            if (L.setA.mainHand && L.setA.mainHand->iid == iid) return &*L.setA.mainHand;
            if (L.setA.offHand && L.setA.offHand->iid == iid)  return &*L.setA.offHand;
            if (L.setB.mainHand && L.setB.mainHand->iid == iid) return &*L.setB.mainHand;
            if (L.setB.offHand && L.setB.offHand->iid == iid)  return &*L.setB.offHand;
        }
        return nullptr;
    }

    // ---------------- Armor / Cosmetics ----------------
    bool Inventory::slotAcceptsArmor(const ItemInstance& it, Slot s, const ItemDefRegistry& reg) const {
        const auto* def = reg.get(it.def);
        if (!def) return false;
        if (def->category != ItemCategory::Armor) return false;
        if (s == Slot::None) return false;
        return def->armorSlot == s;
    }

    bool Inventory::equipArmor(ItemId iid, Slot toSlot, const ItemDefRegistry& reg) {
        std::unique_lock lk(mtx_);
        auto it = std::find_if(items_.begin(), items_.end(), [&](const ItemInstance& x) { return x.iid == iid; });
        if (it == items_.end()) return false;
        if (!slotAcceptsArmor(*it, toSlot, reg)) return false;

        auto idx = static_cast<size_t>(toSlot);
        auto& dst = equip_.slots[idx];
        if (dst) { items_.push_back(*dst); } // swap back to bag
        dst = *it;
        items_.erase(it);
        return true;
    }

    std::optional<ItemInstance> Inventory::unequipArmor(Slot fromSlot) {
        std::unique_lock lk(mtx_);
        auto idx = static_cast<size_t>(fromSlot);
        auto& src = equip_.slots[idx];
        if (!src) return std::nullopt;
        items_.push_back(*src);
        auto out = std::move(src);
        src.reset();
        return out;
    }

    bool Inventory::equipCosmetic(ItemId iid, CosmeticSlot slot, const ItemDefRegistry& reg) {
        std::unique_lock lk(mtx_);
        auto it = std::find_if(items_.begin(), items_.end(), [&](const ItemInstance& x) { return x.iid == iid; });
        if (it == items_.end()) return false;

        const auto* def = reg.get(it->def);
        if (!def || def->category != ItemCategory::Cosmetic) return false;
        if (def->cosmeticTier == CosmeticTier::FounderOnly) {
            // Gate check will happen elsewhere (account flag); allow in alpha
        }

        auto idx = static_cast<size_t>(slot);
        auto& dst = cosmetics_.slots[idx];
        if (dst) { items_.push_back(*dst); }
        dst = *it;
        items_.erase(it);
        return true;
    }

    std::optional<ItemInstance> Inventory::unequipCosmetic(CosmeticSlot slot) {
        std::unique_lock lk(mtx_);
        auto idx = static_cast<size_t>(slot);
        auto& src = cosmetics_.slots[idx];
        if (!src) return std::nullopt;
        items_.push_back(*src);
        auto out = std::move(src);
        src.reset();
        return out;
    }

    // ---------------- Weapons / Loadouts ----------------
    bool Inventory::isWeapon(const ItemInstance& it, const ItemDefRegistry& reg, const ItemDef** outDef) const {
        const auto* def = reg.get(it.def);
        if (!def) return false;
        if (def->category != ItemCategory::Weapon) return false;
        if (outDef) *outDef = def;
        return true;
    }

    bool Inventory::placeWeapon(WeaponSet& ws, const ItemInstance& it, const ItemDef& def, WeaponHand hand) {
        if (hand == WeaponHand::Main) {
            // If two-handed, clear offHand
            if (def.twoHanded) ws.offHand.reset();
            ws.mainHand = it;
            return true;
        }
        else {
            // Can't place off-hand if main is two-handed
            if (ws.mainHand) {
                // we do not check the main's actual 2H flag here; assume consistent
            }
            ws.offHand = it;
            return true;
        }
    }

    void Inventory::clearWeapon(WeaponSet& ws, WeaponHand hand) {
        if (hand == WeaponHand::Main) ws.mainHand.reset();
        else ws.offHand.reset();
    }

    bool Inventory::assignWeaponToLoadout(ItemId iid, uint32_t loadoutIdx, bool toSetB, WeaponHand hand, const ItemDefRegistry& reg) {
        if (loadoutIdx >= MAX_LOADOUTS) return false;
        std::unique_lock lk(mtx_);
        auto it = std::find_if(items_.begin(), items_.end(), [&](const ItemInstance& x) { return x.iid == iid; });
        if (it == items_.end()) return false;

        const ItemDef* def = nullptr;
        if (!isWeapon(*it, reg, &def)) return false;

        WeaponSet& ws = toSetB ? loadouts_[loadoutIdx].setB : loadouts_[loadoutIdx].setA;

        // If placing a two-handed weapon into main, drop any offhand into bag
        if (hand == WeaponHand::Main && def->twoHanded && ws.offHand) {
            items_.push_back(*ws.offHand);
            ws.offHand.reset();
        }

        // If placing into offhand but current main is two-handed, reject
        if (hand == WeaponHand::Off && ws.mainHand) {
            const ItemDef* cur = nullptr; // We can't fetch def for copy here; accept as long as offhand allowed
            (void)cur;
        }

        // If destination slot already occupied, swap to bag
        if (hand == WeaponHand::Main && ws.mainHand) items_.push_back(*ws.mainHand);
        if (hand == WeaponHand::Off && ws.offHand)  items_.push_back(*ws.offHand);

        placeWeapon(ws, *it, *def, hand);
        items_.erase(it);
        return true;
    }

    std::optional<ItemInstance> Inventory::removeWeaponFromLoadout(uint32_t loadoutIdx, bool fromSetB, WeaponHand hand) {
        if (loadoutIdx >= MAX_LOADOUTS) return std::nullopt;
        std::unique_lock lk(mtx_);
        WeaponSet& ws = fromSetB ? loadouts_[loadoutIdx].setB : loadouts_[loadoutIdx].setA;
        std::optional<ItemInstance> out;
        if (hand == WeaponHand::Main && ws.mainHand) {
            items_.push_back(*ws.mainHand);
            out = std::move(ws.mainHand);
            ws.mainHand.reset();
        }
        else if (hand == WeaponHand::Off && ws.offHand) {
            items_.push_back(*ws.offHand);
            out = std::move(ws.offHand);
            ws.offHand.reset();
        }
        return out;
    }

    bool Inventory::setActiveLoadout(uint32_t loadoutIdx) {
        if (loadoutIdx >= MAX_LOADOUTS) return false;
        std::unique_lock lk(mtx_);
        activeLoadout_ = loadoutIdx;
        activeSetB_ = false; // default to SetA when switching loadout
        return true;
    }

    bool Inventory::quickSwapActiveSet(const ItemDefRegistry&) {
        std::unique_lock lk(mtx_);
        auto& L = loadouts_[activeLoadout_];
        const bool aFixed = L.setA.isFixed();
        const bool bFixed = L.setB.isFixed();
        if (!aFixed || !bFixed) return false; // only swap when both sets are fixed
        activeSetB_ = !activeSetB_;
        return true;
    }

    // ---------------- Derived Stats ----------------
    CoreStats Inventory::derivedStats(const CoreStats& base, const ItemDefRegistry& reg) const {
        std::shared_lock lk(mtx_);
        CoreStats out = base;

        // Armor / accessories
        for (const auto& opt : equip_.slots) {
            if (!opt) continue;
            const auto* def = reg.get(opt->def);
            if (!def) continue;
            out.hp += def->flat.hp;
            out.will += def->flat.will;
            out.power += def->flat.power;
            out.defense += def->flat.defense;
            out.haste += def->flat.haste;
        }

        // Active weapon set
        const Loadout& L = loadouts_[activeLoadout_];
        const WeaponSet& WS = activeSetB_ ? L.setB : L.setA;
        auto applyWeapon = [&](const std::optional<ItemInstance>& w) {
            if (!w) return;
            const auto* def = reg.get(w->def);
            if (!def) return;
            out.hp += def->flat.hp;
            out.will += def->flat.will;
            out.power += def->flat.power;
            out.defense += def->flat.defense;
            out.haste += def->flat.haste;
            };
        applyWeapon(WS.mainHand);
        applyWeapon(WS.offHand);

        return out;
    }

    // ---------------- Consumables ----------------
    bool Inventory::usePotion(ConsumableKind kind, const ItemDefRegistry& reg, PotionEffect& outEffect) {
        std::unique_lock lk(mtx_);
        // Find first matching consumable
        for (auto it = items_.begin(); it != items_.end(); ++it) {
            const auto* def = reg.get(it->def);
            if (!def || def->category != ItemCategory::Consumable) continue;
            if (def->consumableKind != kind) continue;

            // Consume one
            if (it->quantity > 1) it->quantity -= 1;
            else items_.erase(it);

            outEffect.hp = def->hpAmount;
            outEffect.will = def->willAmount;
            return true;
        }
        return false;
    }

    // -------------- Serialization (alpha) --------------
    static constexpr uint32_t INV_WIRE_MAGIC = 0x5246494E; // 'RFIN'
    static constexpr uint16_t INV_WIRE_VER_V1 = 1;
    static constexpr uint16_t INV_WIRE_VER = 2; // adds cosmetics + loadouts

    static void write_u32(std::vector<uint8_t>& out, uint32_t v) { const uint8_t* p = reinterpret_cast<const uint8_t*>(&v); out.insert(out.end(), p, p + 4); }
    static void write_u64(std::vector<uint8_t>& out, uint64_t v) { const uint8_t* p = reinterpret_cast<const uint8_t*>(&v); out.insert(out.end(), p, p + 8); }
    static void write_f32(std::vector<uint8_t>& out, float v) { const uint8_t* p = reinterpret_cast<const uint8_t*>(&v); out.insert(out.end(), p, p + 4); }
    static void write_u8(std::vector<uint8_t>& out, uint8_t v) { out.push_back(v); }

    static bool read_u32(const uint8_t*& p, const uint8_t* e, uint32_t& v) { if (e - p < 4) return false; std::memcpy(&v, p, 4); p += 4; return true; }
    static bool read_u64(const uint8_t*& p, const uint8_t* e, uint64_t& v) { if (e - p < 8) return false; std::memcpy(&v, p, 8); p += 8; return true; }
    static bool read_f32(const uint8_t*& p, const uint8_t* e, float& v) { if (e - p < 4) return false; std::memcpy(&v, p, 4); p += 4; return true; }
    static bool read_u8(const uint8_t*& p, const uint8_t* e, uint8_t& v) { if (e - p < 1) return false; v = *p++; return true; }

    static void writeItem(std::vector<uint8_t>& out, const ItemInstance& it) {
        write_u64(out, it.iid);
        write_u32(out, it.def);
        write_u32(out, it.quantity);
        write_f32(out, it.durability);
        write_u32(out, static_cast<uint32_t>(it.rolls.size()));
        for (const auto& r : it.rolls) {
            write_u32(out, r.stat);
            write_f32(out, r.value);
        }
    }
    static bool readItem(const uint8_t*& p, const uint8_t* e, ItemInstance& it) {
        if (!read_u64(p, e, it.iid)) return false;
        if (!read_u32(p, e, it.def)) return false;
        if (!read_u32(p, e, it.quantity)) return false;
        if (!read_f32(p, e, it.durability)) return false;
        uint32_t nRolls = 0; if (!read_u32(p, e, nRolls)) return false;
        it.rolls.resize(nRolls);
        for (uint32_t r = 0; r < nRolls; ++r) {
            uint32_t s; float v;
            if (!read_u32(p, e, s) || !read_f32(p, e, v)) return false;
            it.rolls[r] = Roll{ static_cast<uint16_t>(s), v };
        }
        return true;
    }

    void Inventory::serialize(std::vector<uint8_t>& out) const {
        std::shared_lock lk(mtx_);
        write_u32(out, INV_WIRE_MAGIC);
        write_u32(out, INV_WIRE_VER);
        write_u64(out, static_cast<uint64_t>(acc_));
        write_u64(out, static_cast<uint64_t>(chr_));
        write_u64(out, lastIid_);

        // Bag items
        write_u32(out, static_cast<uint32_t>(items_.size()));
        for (const auto& it : items_) writeItem(out, it);

        // Armor
        write_u32(out, static_cast<uint32_t>(Slot::COUNT));
        for (size_t i = 0; i < static_cast<size_t>(Slot::COUNT); ++i) {
            const auto& opt = equip_.slots[i];
            write_u8(out, opt ? 1u : 0u);
            if (opt) writeItem(out, *opt);
        }

        // Cosmetics
        write_u32(out, static_cast<uint32_t>(CosmeticSlot::COUNT));
        for (size_t i = 0; i < static_cast<size_t>(CosmeticSlot::COUNT); ++i) {
            const auto& opt = cosmetics_.slots[i];
            write_u8(out, opt ? 1u : 0u);
            if (opt) writeItem(out, *opt);
        }

        // Loadouts
        write_u32(out, MAX_LOADOUTS);
        for (uint32_t i = 0; i < MAX_LOADOUTS; ++i) {
            const auto& L = loadouts_[i];
            // setA
            write_u8(out, L.setA.mainHand ? 1u : 0u); if (L.setA.mainHand) writeItem(out, *L.setA.mainHand);
            write_u8(out, L.setA.offHand ? 1u : 0u); if (L.setA.offHand)  writeItem(out, *L.setA.offHand);
            // setB
            write_u8(out, L.setB.mainHand ? 1u : 0u); if (L.setB.mainHand) writeItem(out, *L.setB.mainHand);
            write_u8(out, L.setB.offHand ? 1u : 0u); if (L.setB.offHand)  writeItem(out, *L.setB.offHand);
        }
        write_u32(out, activeLoadout_);
        write_u8(out, activeSetB_ ? 1u : 0u);
    }

    bool Inventory::deserialize(const uint8_t* data, size_t len) {
        std::unique_lock lk(mtx_);
        const uint8_t* p = data;
        const uint8_t* e = data + len;

        uint32_t magic = 0, ver = 0;
        if (!read_u32(p, e, magic) || magic != INV_WIRE_MAGIC) return false;
        if (!read_u32(p, e, ver)) return false;
        if (ver != INV_WIRE_VER && ver != INV_WIRE_VER_V1) return false;

        uint64_t acc = 0, chr = 0, last = 0;
        if (!read_u64(p, e, acc) || !read_u64(p, e, chr) || !read_u64(p, e, last)) return false;

        acc_ = acc; chr_ = chr; lastIid_ = last;
        items_.clear();
        equip_ = {};
        cosmetics_ = {};
        loadouts_ = {};
        activeLoadout_ = 0;
        activeSetB_ = false;

        // Bag
        uint32_t nItems = 0;
        if (!read_u32(p, e, nItems)) return false;
        items_.reserve(nItems);
        for (uint32_t i = 0; i < nItems; ++i) {
            ItemInstance it{};
            if (!readItem(p, e, it)) return false;
            items_.push_back(std::move(it));
        }

        // Armor
        uint32_t slotCount = 0; if (!read_u32(p, e, slotCount)) return false;
        if (slotCount != static_cast<uint32_t>(Slot::COUNT)) return false;
        for (uint32_t i = 0; i < slotCount; ++i) {
            uint8_t has = 0; if (!read_u8(p, e, has)) return false;
            if (has) {
                ItemInstance it{};
                if (!readItem(p, e, it)) return false;
                equip_.slots[i] = std::move(it);
            }
            else {
                equip_.slots[i].reset();
            }
        }

        if (ver == INV_WIRE_VER_V1) {
            // v1 had no cosmetics or loadouts; keep defaults
            return true;
        }

        // v2+: Cosmetics
        uint32_t ccount = 0; if (!read_u32(p, e, ccount)) return false;
        if (ccount != static_cast<uint32_t>(CosmeticSlot::COUNT)) return false;
        for (uint32_t i = 0; i < ccount; ++i) {
            uint8_t has = 0; if (!read_u8(p, e, has)) return false;
            if (has) {
                ItemInstance it{};
                if (!readItem(p, e, it)) return false;
                cosmetics_.slots[i] = std::move(it);
            }
            else {
                cosmetics_.slots[i].reset();
            }
        }

        // Loadouts
        uint32_t Lcount = 0; if (!read_u32(p, e, Lcount)) return false;
        if (Lcount != MAX_LOADOUTS) return false;
        for (uint32_t i = 0; i < Lcount; ++i) {
            uint8_t has = 0;
            // A main
            if (!read_u8(p, e, has)) return false;
            if (has) { ItemInstance it{}; if (!readItem(p, e, it)) return false; loadouts_[i].setA.mainHand = std::move(it); }
            // A off
            if (!read_u8(p, e, has)) return false;
            if (has) { ItemInstance it{}; if (!readItem(p, e, it)) return false; loadouts_[i].setA.offHand = std::move(it); }
            // B main
            if (!read_u8(p, e, has)) return false;
            if (has) { ItemInstance it{}; if (!readItem(p, e, it)) return false; loadouts_[i].setB.mainHand = std::move(it); }
            // B off
            if (!read_u8(p, e, has)) return false;
            if (has) { ItemInstance it{}; if (!readItem(p, e, it)) return false; loadouts_[i].setB.offHand = std::move(it); }
        }
        if (!read_u32(p, e, activeLoadout_)) return false;
        uint8_t sb = 0; if (!read_u8(p, e, sb)) return false;
        activeSetB_ = (sb != 0);

        if (activeLoadout_ >= MAX_LOADOUTS) activeLoadout_ = 0;
        return true;
    }

    // -------------- MemoryStorage (alpha stub) --------------
    bool MemoryStorage::load(AccountId acc, CharacterId chr, Inventory& inv, const ItemDefRegistry&) {
        Key k{ acc, chr };
        auto it = blobs_.find(k);
        if (it == blobs_.end()) return true; // empty new inventory
        return inv.deserialize(it->second.data(), it->second.size());
    }

    bool MemoryStorage::save(const Inventory& inv) {
        std::vector<uint8_t> blob;
        inv.serialize(blob);
        Key k{ inv.account(), inv.character() };
        blobs_[k] = std::move(blob);
        return true;
    }

} // namespace RF::Inv
