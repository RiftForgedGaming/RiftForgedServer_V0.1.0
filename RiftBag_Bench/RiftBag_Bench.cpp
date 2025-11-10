// SPDX-License-Identifier: MIT
// File: bench/RiftBag_Bench.cpp
#include <iostream>
#include <iomanip>
#include <chrono>
#include <vector>
#include <string>
#include <cassert>

#include "include/RiftBag/RiftBag.hpp"

using namespace RiftBag;

// ----- trivial permissive validator (accept everything for bench) -----
struct PermissiveValidator final : IValidator {
    bool canPerformArmor(std::uint32_t /*def*/, Armor /*slot*/, int /*playerLevel*/, std::string* why) const override {
        if (why) why->clear();
        return true;
    }
    bool canPerformWeapon(std::uint32_t /*def*/, std::uint8_t /*loadout*/, SetAB /*set*/, Hand /*hand*/,
        int /*playerLevel*/, std::string* why) const override {
        if (why) why->clear();
        return true;
    }
};

// ----- helpers --------------------------------------------------------------
static const char* whereName(Where w) {
    switch (w) {
    case Where::Grid:      return "Grid";
    case Where::Armor:     return "Armor";
    case Where::Weapon:    return "Weapon";
    case Where::Materials: return "Materials";
    case Where::Particles: return "Particles";
    case Where::Active:    return "Active";
    default:               return "?";
    }
}

static void printDelta(const char* tag, const std::optional<Delta>& dopt) {
    if (!dopt) {
        std::cout << tag << ": <no-op>\n";
        return;
    }
    const Delta& d = *dopt;
    if (d.rows.empty()) {
        std::cout << tag << ": <empty-delta>\n";
        return;
    }
    std::cout << tag << ":\n";
    for (const auto& r : d.rows) {
        std::cout << "  [" << whereName(r.where) << "]"
            << " slot=" << r.slotIndex
            << " iid=" << r.iid
            << " def=" << r.def
            << " qty=" << r.qty;
        if (!r.meta.empty()) std::cout << " meta=\"" << r.meta << "\"";
        std::cout << "\n";
    }
}

static void printHead(const char* s) {
    std::cout << "\n=== " << s << " ===\n";
}

// ----- main bench -----------------------------------------------------------
int main() {
    PermissiveValidator val;
    Bag bag(/*initial*/{}, &val);

    // For readability in output
    const auto DEF_SWORD = StableId("WEAPON:SWORD_OF_WILL");
    const auto DEF_RIFLE = StableId("WEAPON:RIFLE_OF_WILL");
    const auto DEF_BOW = StableId("WEAPON:BOW_OF_WILL");
    const auto DEF_CHEST = StableId("ARMOR:CHEST_PLATE");

    printHead("Initial addToGrid (Sword/Rifle/Bow)");
    std::uint32_t sSlot = 0, rSlot = 0, bSlot = 0;
    printDelta("add Sword", bag.addToGrid(DEF_SWORD, "seed", &sSlot));
    printDelta("add Rifle", bag.addToGrid(DEF_RIFLE, "seed", &rSlot));
    printDelta("add Bow", bag.addToGrid(DEF_BOW, "seed", &bSlot));

    // Sanity: find back by iid
    ItemId swordIid = 0, rifleIid = 0, bowIid = 0;
    {
        const auto& m = bag.view();
        swordIid = m.grid[sSlot] ? m.grid[sSlot]->iid : 0;
        rifleIid = m.grid[rSlot] ? m.grid[rSlot]->iid : 0;
        bowIid = m.grid[bSlot] ? m.grid[bSlot]->iid : 0;
    }

    printHead("moveGrid (swap sword & rifle)");
    printDelta("moveGrid", bag.moveGrid(sSlot, static_cast<int>(rSlot)));

    printHead("equipWeapon (Loadout 0, Set A, Left)");
    printDelta("equipWeapon", bag.equipWeapon(/*loadout=*/0, SetAB::A, Hand::Left, rifleIid, /*playerLevel=*/1).delta);

    printHead("addToGrid Chest, then equipArmor Chest");
    std::uint32_t chestSlot = 0;
    printDelta("add Chest", bag.addToGrid(DEF_CHEST, "seed", &chestSlot));
    {
        ItemId chestIid = bag.view().grid[chestSlot] ? bag.view().grid[chestSlot]->iid : 0;
        printDelta("equipArmor", bag.equipArmor(Armor::Chest, chestIid, /*playerLevel=*/1).delta);
    }

    printHead("unequipArmor Chest (auto slot)");
    printDelta("unequipArmor", bag.unequipArmor(Armor::Chest, std::nullopt));

    printHead("resizeGrid -> 50");
    printDelta("resizeGrid(50)", bag.resizeGrid(50));

    printHead("attempt invalid shrink to 32 (should fail if tail non-empty)");
    auto shrink = bag.resizeGrid(32);
    if (!shrink) std::cout << "shrink refused (tail not empty) — OK\n";
    else         printDelta("resizeGrid(32)", shrink);

    // ---- micro-perf: 10k add/remove ----
    printHead("micro-perf: 10k add/remove");
    const auto start = std::chrono::steady_clock::now();
    std::vector<ItemId> iids;
    iids.reserve(10000);
    for (int i = 0; i < 10000; ++i) {
        auto d = bag.addToGrid(DEF_SWORD);
        if (d && !d->rows.empty()) {
            // grab iid from the row we just placed
            const auto& last = d->rows.back();
            if (last.iid) iids.push_back(last.iid);
        }
    }
    for (auto id : iids) {
        (void)bag.removeFromGrid(id);
    }
    const auto end = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - start).count();
    std::cout << "add/remove 10k took " << std::fixed << std::setprecision(2) << ms << " ms\n";

    // ---- final snapshot of handful of state ----
    printHead("final state peek");
    const auto& m = bag.view();
    std::cout << "gridCapacity=" << int(m.gridCapacity)
        << " activeLoadout=" << int(m.activeLoadout)
        << " activeSet=" << (m.activeSet == SetAB::A ? "A" : "B") << "\n";
    int used = 0;
    for (const auto& s : m.grid) if (s) ++used;
    std::cout << "grid used " << used << " / " << m.grid.size() << "\n";

    std::cout << "\nRiftBag_Bench complete.\n";
    return 0;
}
