// SPDX-License-Identifier: MIT
// File: src/RiftBag/RiftBag.cpp
#include "pch.h"
#include "../../include/RiftBag/RiftBag.hpp"

#include <algorithm>
#include <utility>

namespace RiftBag {

    // ======== IID generator =====================================================

    static std::atomic<std::uint64_t>& gIidCounter() {
        static std::atomic<std::uint64_t> c{ 1000ULL };
        return c;
    }

    std::uint64_t Bag::DefaultIid() {
        return ++gIidCounter();
    }

    // ======== Ctor / config =====================================================

    Bag::Bag(Model initial, const IValidator* validator)
        : m_(std::move(initial))
        , gate_(validator)
        , nextIid_(&Bag::DefaultIid) {
        if (m_.grid.size() < m_.gridCapacity) {
            m_.grid.resize(m_.gridCapacity);
        }
    }

    void Bag::setIidGenerator(IidGen g) {
        nextIid_ = g ? g : &Bag::DefaultIid;
    }

    // ======== Queries ===========================================================

    int Bag::findGridSlotById(ItemId iid) const noexcept {
        for (std::size_t i = 0; i < m_.grid.size(); ++i) {
            const auto& s = m_.grid[i];
            if (s && s->iid == iid) return static_cast<int>(i);
        }
        return -1;
    }

    bool Bag::hasInGrid(ItemId iid) const noexcept {
        return findGridSlotById(iid) >= 0;
    }

    bool Bag::hasInEquip(ItemId iid) const noexcept {
        for (const auto& a : m_.armor) {
            if (a && a->iid == iid) return true;
        }
        for (const auto& L : m_.loadouts) {
            if ((L.sets[0].left && L.sets[0].left->iid == iid) ||
                (L.sets[0].right && L.sets[0].right->iid == iid) ||
                (L.sets[1].left && L.sets[1].left->iid == iid) ||
                (L.sets[1].right && L.sets[1].right->iid == iid)) {
                return true;
            }
        }
        return false;
    }

    int Bag::firstFreeGrid() const noexcept {
        for (std::size_t i = 0; i < m_.grid.size(); ++i) {
            if (!m_.grid[i].has_value()) return static_cast<int>(i);
        }
        return -1;
    }

    void Bag::putGrid(std::uint32_t slot, Item it, Delta& d) {
        if (slot >= m_.grid.size()) m_.grid.resize(static_cast<std::size_t>(slot) + 1);
        m_.grid[slot] = std::move(it);
        const auto& placed = *m_.grid[slot];
        d.add(Where::Grid, static_cast<std::int32_t>(slot), placed.iid, placed.def, 1, placed.meta);
    }

    void Bag::clearGrid(std::uint32_t slot, Delta& d) {
        if (slot >= m_.grid.size()) return;
        if (m_.grid[slot].has_value()) {
            Item prev = *m_.grid[slot];
            m_.grid[slot].reset();
            d.add(Where::Grid, static_cast<std::int32_t>(slot), prev.iid, 0, 0, {});
        }
    }

    // ======== Grid ops ==========================================================

    std::optional<Delta> Bag::addToGrid(std::uint32_t def, std::string_view meta, std::uint32_t* outSlot) {
        int s = firstFreeGrid();
        if (s < 0) return std::nullopt;

        Item it;
        it.iid = nextIid_();
        it.def = def;
        it.meta = std::string(meta);

        Delta d;
        putGrid(static_cast<std::uint32_t>(s), std::move(it), d);
        if (outSlot) *outSlot = static_cast<std::uint32_t>(s);
        return d;
    }

    std::optional<Delta> Bag::moveGrid(std::uint32_t from, std::int32_t to) {
        if (from >= m_.grid.size()) return std::nullopt;
        if (to < 0 || static_cast<std::size_t>(to) >= m_.grid.size()) return std::nullopt;
        if (!m_.grid[from]) return std::nullopt;

        const std::uint32_t dst = static_cast<std::uint32_t>(to);
        if (from == dst) {
            // No-op: still emit “set” so UI can reconcile if you want; or return empty.
            Delta d;
            const auto& cur = *m_.grid[from];
            d.add(Where::Grid, static_cast<std::int32_t>(from), cur.iid, cur.def, 1, cur.meta);
            return d;
        }

        // Swap and emit rows for both positions
        Delta d;
        std::optional<Item> a = m_.grid[from];
        std::optional<Item> b = m_.grid[dst];

        std::swap(m_.grid[from], m_.grid[dst]);

        // From slot new state
        if (m_.grid[from]) {
            const auto& x = *m_.grid[from];
            d.add(Where::Grid, static_cast<std::int32_t>(from), x.iid, x.def, 1, x.meta);
        }
        else {
            d.add(Where::Grid, static_cast<std::int32_t>(from), a ? a->iid : 0, 0, 0, {});
        }

        // Dest slot new state
        if (m_.grid[dst]) {
            const auto& x = *m_.grid[dst];
            d.add(Where::Grid, static_cast<std::int32_t>(dst), x.iid, x.def, 1, x.meta);
        }
        else {
            d.add(Where::Grid, static_cast<std::int32_t>(dst), b ? b->iid : 0, 0, 0, {});
        }

        return d;
    }

    std::optional<Delta> Bag::removeFromGrid(ItemId iid) {
        const int s = findGridSlotById(iid);
        if (s < 0) return std::nullopt;
        Delta d;
        clearGrid(static_cast<std::uint32_t>(s), d);
        return d;
    }

    std::optional<Delta> Bag::resizeGrid(std::uint8_t newCapacity) {
        if (newCapacity == m_.gridCapacity) return Delta{}; // valid no-op

        if (newCapacity < m_.gridCapacity) {
            // Ensure we won't drop items
            for (std::size_t i = newCapacity; i < m_.grid.size(); ++i) {
                if (m_.grid[i].has_value()) return std::nullopt;
            }
            m_.grid.resize(newCapacity);
        }
        else {
            m_.grid.resize(newCapacity);
        }
        m_.gridCapacity = newCapacity;

        Delta d;
        // Special marker row to let the UI/wire know capacity changed (no specific slot)
        d.add(Where::Grid, -1, 0, 0, newCapacity, {});
        return d;
    }

    // ======== Armor =============================================================

    Bag::EquipResult Bag::equipArmor(Armor slot, ItemId gridItemIid, int playerLevel) {
        EquipResult res{};
        const int src = findGridSlotById(gridItemIid);
        if (src < 0) { res.error = "item not in bag"; return res; }

        const auto& srcOpt = m_.grid[static_cast<std::size_t>(src)];
        if (!srcOpt) { res.error = "source slot empty"; return res; }

        const std::uint32_t def = srcOpt->def;
        if (gate_) {
            if (!gate_->canPerformArmor(def, slot, playerLevel, &res.error)) return res;
        }

        const std::size_t dstIdx = static_cast<std::size_t>(slot);

        // If armor occupied, find a free bag slot to drop it
        std::optional<std::uint32_t> freeSlot;
        if (m_.armor[dstIdx].has_value()) {
            int f = firstFreeGrid();
            if (f < 0) { res.error = "no free bag slot to store displaced armor"; return res; }
            freeSlot = static_cast<std::uint32_t>(f);
        }

        Delta d;

        // If occupied, move armor back to bag
        if (m_.armor[dstIdx]) {
            Item displaced = *m_.armor[dstIdx];
            m_.armor[dstIdx].reset();
            putGrid(*freeSlot, std::move(displaced), d);
        }

        // Move grid->armor
        Item moving = *srcOpt;
        m_.grid[static_cast<std::size_t>(src)].reset();
        d.add(Where::Grid, static_cast<std::int32_t>(src), moving.iid, 0, 0, {}); // cleared
        m_.armor[dstIdx] = moving;
        d.add(Where::Armor, static_cast<std::int32_t>(dstIdx), moving.iid, moving.def, 1, moving.meta);

        res.delta = std::move(d);
        return res;
    }

    std::optional<Delta> Bag::unequipArmor(Armor slot, std::optional<std::uint32_t> toGrid) {
        const std::size_t idx = static_cast<std::size_t>(slot);
        if (!m_.armor[idx]) return std::nullopt;

        std::uint32_t dst = toGrid.value_or(static_cast<std::uint32_t>(firstFreeGrid()));
        if (dst >= m_.grid.size()) m_.grid.resize(dst + 1);
        if (m_.grid[dst]) return std::nullopt; // no free slot

        Delta d;

        Item moving = *m_.armor[idx];
        m_.armor[idx].reset();
        d.add(Where::Armor, static_cast<std::int32_t>(idx), 0, 0, 0, {}); // cleared
        putGrid(dst, std::move(moving), d);

        return d;
    }

    // ======== Weapons ===========================================================

    Bag::EquipResult Bag::equipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
        ItemId gridItemIid, int playerLevel) {
        EquipResult res{};

        // validate source
        const int src = findGridSlotById(gridItemIid);
        if (src < 0) { res.error = "item not in bag"; return res; }
        const auto& srcOpt = m_.grid[static_cast<std::size_t>(src)];
        if (!srcOpt) { res.error = "source slot empty"; return res; }

        // validate gates
        const std::uint32_t def = srcOpt->def;
        if (gate_) {
            if (!gate_->canPerformWeapon(def, loadout, set, hand, playerLevel, &res.error)) return res;
        }

        // resolve target references
        const std::size_t L = static_cast<std::size_t>(loadout);
        if (L >= m_.loadouts.size()) { res.error = "invalid loadout"; return res; }
        const std::size_t S = static_cast<std::size_t>(set);

        std::optional<Item>& dstRef = (hand == Hand::Left)
            ? m_.loadouts[L].sets[S].left
            : m_.loadouts[L].sets[S].right;

        // find free bag slot if displacing
        std::optional<std::uint32_t> freeSlot;
        if (dstRef) {
            int f = firstFreeGrid();
            if (f < 0) { res.error = "no free bag slot to store displaced weapon"; return res; }
            freeSlot = static_cast<std::uint32_t>(f);
        }

        Delta d;

        // clear source grid
        Item moving = *srcOpt;
        m_.grid[static_cast<std::size_t>(src)].reset();
        d.add(Where::Grid, static_cast<std::int32_t>(src), moving.iid, 0, 0, {});

        // displace existing
        if (dstRef) {
            Item displaced = *dstRef;
            dstRef.reset();
            putGrid(*freeSlot, std::move(displaced), d);
        }

        // set weapon slot
        dstRef = moving;
        const std::uint32_t key = packWeaponKey(loadout, set, hand);
        d.add(Where::Weapon, static_cast<std::int32_t>(key), moving.iid, moving.def, 1, moving.meta);

        res.delta = std::move(d);
        return res;
    }

    std::optional<Delta> Bag::unequipWeapon(std::uint8_t loadout, SetAB set, Hand hand,
        std::optional<std::uint32_t> toGrid) {
        const std::size_t L = static_cast<std::size_t>(loadout);
        if (L >= m_.loadouts.size()) return std::nullopt;
        const std::size_t S = static_cast<std::size_t>(set);

        std::optional<Item>& slotRef = (hand == Hand::Left)
            ? m_.loadouts[L].sets[S].left
            : m_.loadouts[L].sets[S].right;

        if (!slotRef) return std::nullopt;

        std::uint32_t dst = toGrid.value_or(static_cast<std::uint32_t>(firstFreeGrid()));
        if (dst >= m_.grid.size()) m_.grid.resize(dst + 1);
        if (m_.grid[dst]) return std::nullopt;

        Delta d;

        Item moving = *slotRef;
        slotRef.reset();
        const std::uint32_t key = packWeaponKey(loadout, set, hand);
        d.add(Where::Weapon, static_cast<std::int32_t>(key), 0, 0, 0, {}); // cleared weapon slot
        putGrid(dst, std::move(moving), d);

        return d;
    }

    // ======== Active selection ==================================================

    std::optional<Delta> Bag::setActive(std::uint8_t loadout, SetAB set) {
        if (loadout >= m_.loadouts.size()) return std::nullopt;
        if (m_.activeLoadout == loadout && m_.activeSet == set) return std::nullopt;

        m_.activeLoadout = loadout;
        m_.activeSet = set;

        Delta d;
        const std::uint32_t key = (std::uint32_t(loadout) << 8)
            | std::uint32_t(static_cast<std::uint8_t>(set));
        d.add(Where::Active, static_cast<std::int32_t>(key), 0, 0, 0, {});
        return d;
    }

} // namespace RiftBag
