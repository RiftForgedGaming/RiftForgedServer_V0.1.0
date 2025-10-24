// Build: VS2022, /std:c++20, Release (/O2). Link RiftInventory.lib
#define NOMINMAX
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include <memory>
#include <cmath>     // cos/sin
#include <utility>   // std::pair

#include "inventory/item_types.hpp"
#include "inventory/item_defs.hpp"
#include "inventory/item_instance.hpp"
#include "inventory/equipment.hpp"
#include "inventory/inventory.hpp"

// NEW
#include "inventory/weapon_profile.hpp"
#include "abilities/weapon_mods.hpp"

using Clock = std::chrono::steady_clock;

template<typename F>
static inline double bench_seconds(F&& fn) {
    auto t0 = Clock::now();
    fn();
    auto t1 = Clock::now();
    return std::chrono::duration<double>(t1 - t0).count();
}

static void print_hw() {
    std::cout << "Concurrency hint: " << std::thread::hardware_concurrency() << "\n";
}

// ==== Seed the new ItemDef layout (armor, weapons, cosmetics, potions) ====
static void seed_item_defs(RF::Inv::ItemDefRegistry& reg) {
    using namespace RF::Inv;

    // Armor
    {
        ItemDef d{}; d.id = 1001; d.name = "Iron Helm"; d.category = ItemCategory::Armor; d.rarity = Rarity::Common;
        d.armorSlot = Slot::Head; d.flat = { 25.f,0.f,0.f,5.f,0.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 1002; d.name = "Leather Gloves"; d.category = ItemCategory::Armor; d.rarity = Rarity::Uncommon;
        d.armorSlot = Slot::Hands; d.flat = { 5.f,0.f,1.f,2.f,1.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 1003; d.name = "Greaves"; d.category = ItemCategory::Armor; d.rarity = Rarity::Common;
        d.armorSlot = Slot::Legs; d.flat = { 10.f,0.f,0.f,3.f,0.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 1010; d.name = "Ring"; d.category = ItemCategory::Armor; d.rarity = Rarity::Rare;
        d.armorSlot = Slot::Accessory2; d.flat = { 0.f,5.f,3.f,0.f,0.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 1011; d.name = "Charm"; d.category = ItemCategory::Armor; d.rarity = Rarity::Rare;
        d.armorSlot = Slot::Accessory1; d.flat = { 0.f,10.f,2.f,0.f,0.f }; reg.upsert(d);
    }

    // Weapons
    {
        ItemDef d{}; d.id = 2001; d.name = "Rusty Sword"; d.category = ItemCategory::Weapon; d.rarity = Rarity::Common;
        d.weaponClass = WeaponClass::Melee; d.twoHanded = false; d.flat = { 0.f,0.f,8.f,0.f,0.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 2002; d.name = "Ash Bow"; d.category = ItemCategory::Weapon; d.rarity = Rarity::Uncommon;
        d.weaponClass = WeaponClass::Bow; d.twoHanded = true; d.flat = { 0.f,0.f,10.f,0.f,1.f }; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 2003; d.name = "Dagger"; d.category = ItemCategory::Weapon; d.rarity = Rarity::Common;
        d.weaponClass = WeaponClass::Melee; d.twoHanded = false; d.flat = { 0.f,0.f,5.f,0.f,0.5f }; reg.upsert(d);
    }
    // NEW: Gun
    {
        ItemDef d{}; d.id = 2010; d.name = "Pistol"; d.category = ItemCategory::Weapon; d.rarity = Rarity::Uncommon;
        d.weaponClass = WeaponClass::Gun; d.twoHanded = false; d.flat = { 0.f,0.f,9.f,0.f,0.5f }; reg.upsert(d);
    }

    // Potions
    {
        ItemDef d{}; d.id = 3001; d.name = "Small Health Potion"; d.category = ItemCategory::Consumable; d.rarity = Rarity::Common;
        d.consumableKind = ConsumableKind::PotionHP; d.hpAmount = 50.f; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 3002; d.name = "Small Will Potion"; d.category = ItemCategory::Consumable; d.rarity = Rarity::Common;
        d.consumableKind = ConsumableKind::PotionWill; d.willAmount = 30.f; reg.upsert(d);
    }

    // Cosmetics
    {
        ItemDef d{}; d.id = 4001; d.name = "Traveler Outfit"; d.category = ItemCategory::Cosmetic; d.rarity = Rarity::Uncommon;
        d.cosmeticTier = CosmeticTier::Regular; d.cosmeticTag = "Outfit_Traveler"; reg.upsert(d);
    }
    {
        ItemDef d{}; d.id = 4002; d.name = "Founder’s Cape"; d.category = ItemCategory::Cosmetic; d.rarity = Rarity::Epic;
        d.cosmeticTier = CosmeticTier::FounderOnly; d.cosmeticTag = "FoundersCape"; reg.upsert(d);
    }
}

struct CaseCfg {
    uint32_t inventories = 100'000;
    uint32_t items_per_inv = 36;
    uint32_t ops = 100;
    uint32_t threads = 32;
};

// Helpers to pick items from bag
struct Picks {
    RF::Inv::ItemId helm = 0, gloves = 0, legs = 0, ring = 0, charm = 0;
    RF::Inv::ItemId sword = 0, dagger = 0, bow2h = 0, pistol = 0;
    RF::Inv::ItemId outfit = 0, foundersCape = 0;
    RF::Inv::ItemId hpPotion = 0, willPotion = 0;
};

static Picks scan_bag(const RF::Inv::Inventory& inv, const RF::Inv::ItemDefRegistry& defs) {
    using namespace RF::Inv;
    Picks p{};
    for (const auto& it : inv.items()) {
        const auto* d = defs.get(it.def);
        if (!d) continue;
        switch (d->category) {
        case ItemCategory::Armor:
            if (d->armorSlot == Slot::Head && !p.helm)   p.helm = it.iid;
            if (d->armorSlot == Slot::Hands && !p.gloves) p.gloves = it.iid;
            if (d->armorSlot == Slot::Legs && !p.legs)   p.legs = it.iid;
            if (d->armorSlot == Slot::Accessory2 && !p.ring)   p.ring = it.iid;
            if (d->armorSlot == Slot::Accessory1 && !p.charm)  p.charm = it.iid;
            break;
        case ItemCategory::Weapon:
            if (d->weaponClass == RF::Inv::WeaponClass::Gun && !p.pistol) p.pistol = it.iid;
            else if (d->twoHanded && !p.bow2h) p.bow2h = it.iid;
            else {
                if (d->weaponClass == WeaponClass::Melee && !p.sword) p.sword = it.iid;
                if (d->weaponClass == WeaponClass::Melee && !p.dagger && p.sword) p.dagger = it.iid;
            }
            break;
        case ItemCategory::Consumable:
            if (d->consumableKind == ConsumableKind::PotionHP && !p.hpPotion)   p.hpPotion = it.iid;
            if (d->consumableKind == ConsumableKind::PotionWill && !p.willPotion) p.willPotion = it.iid;
            break;
        case ItemCategory::Cosmetic:
            if (d->cosmeticTier == CosmeticTier::FounderOnly && !p.foundersCape) p.foundersCape = it.iid;
            else if (!p.outfit) p.outfit = it.iid;
            break;
        default: break;
        }
    }
    return p;
}

// ---------- SolarBurst micro-sim (no Bullet) ----------
struct SBParams { float radius; float knockbackSpeed; bool selfImmunity; };
struct SBStats { uint64_t affected = 0; double impulseSum = 0.0; };

static SBStats SolarBurstSim(const RF::Inv::WeaponProfile& wp,
    const SBParams& in,
    const std::pair<float, float>* targets,
    size_t targetCount)

{
    using namespace RiftAbilities;
    const auto coeffs = ComputeSolarBurstCoeffs(wp);
    const float R = std::max(0.0f, in.radius * coeffs.radiusMul);
    const float R2 = R * R;
    const float kb = in.knockbackSpeed * coeffs.knockbackMul;

    SBStats s{};
    for (size_t i = 0; i < targetCount; ++i) {
        const float dx = targets[i].first;
        const float dy = targets[i].second;
        const float d2 = dx * dx + dy * dy;
        if (d2 > R2) continue;
        s.affected++;
        s.impulseSum += kb;
    }
    return s;

}

int main() {
    using namespace RF::Inv;

    std::cout << "RiftInventory Bench — alpha (loadouts/cosmetics/potions + SolarBurstSim)\n";
    print_hw();

    CaseCfg cfg{};
    std::cout << "Config: inventories=" << cfg.inventories
        << " items_per_inv=" << cfg.items_per_inv
        << " ops=" << cfg.ops
        << " threads=" << cfg.threads << "\n\n";

    ItemDefRegistry defs;
    seed_item_defs(defs);

    // Pre-generate starter kit (include pistol)
    std::vector<ItemInstance> starter;
    starter.reserve(cfg.items_per_inv);
    {
        std::mt19937_64 rng(1337);
        std::uniform_real_distribution<float> dur(0.5f, 1.0f);
        const ItemDefId candidates[] = {
            1001,1002,1003,1010,1011,      // armor
            2001,2002,2003,2010,           // weapons incl pistol
            3001,3002,                     // potions
            4001,4002                      // cosmetics
        };
        const int candCount = int(sizeof(candidates) / sizeof(candidates[0]));
        std::uniform_int_distribution<int> choose(0, candCount - 1);
        for (uint32_t i = 0; i < cfg.items_per_inv; ++i) {
            ItemInstance it{};
            it.iid = 0;
            it.def = candidates[choose(rng)];
            it.quantity = 1;
            it.durability = dur(rng);
            const auto* d = defs.get(it.def);
            if (d && d->category == ItemCategory::Consumable) it.quantity = 3;
            starter.push_back(it);
        }
    }

    // -------- Phase 1: Create+Add --------
    std::vector<std::unique_ptr<Inventory>> invs;
    invs.reserve(cfg.inventories);
    double t_create = bench_seconds([&] {
        for (uint32_t i = 0; i < cfg.inventories; ++i) {
            auto inv = std::make_unique<Inventory>(/*acc*/1, /*chr*/static_cast<uint64_t>(i + 1));
            for (const auto& it : starter) inv->add(it);
            invs.emplace_back(std::move(inv));
        }
        });
    const uint64_t total_items = uint64_t(cfg.inventories) * cfg.items_per_inv;
    std::cout << "[Phase 1] Create+Add: " << t_create << " s | "
        << (total_items / t_create) << " items/sec\n";

    // -------- Phase 2: Equip/Loadouts/Cosmetics/Derived+Swap --------
    CoreStats base{ 100.f, 50.f, 10.f, 5.f, 0.f };
    std::atomic<uint64_t> cycles_done{ 0 };
    double t_ops = bench_seconds([&] {
        std::vector<std::thread> pool;
        uint32_t threads = std::max(1u, cfg.threads);
        pool.reserve(threads);

        auto worker = [&](uint32_t tid) {
            for (uint32_t idx = tid; idx < cfg.inventories; idx += threads) {
                auto& inv = *invs[idx];
                Picks p = scan_bag(inv, defs);

                // Armor
                if (p.helm)   inv.equipArmor(p.helm, Slot::Head, defs);
                if (p.gloves) inv.equipArmor(p.gloves, Slot::Hands, defs);
                if (p.legs)   inv.equipArmor(p.legs, Slot::Legs, defs);
                if (p.ring)   inv.equipArmor(p.ring, Slot::Accessory2, defs);
                if (p.charm)  inv.equipArmor(p.charm, Slot::Accessory1, defs);

                // Cosmetics
                if (p.outfit)       inv.equipCosmetic(p.outfit, CosmeticSlot::Outfit, defs);
                if (p.foundersCape) inv.equipCosmetic(p.foundersCape, CosmeticSlot::Back, defs);

                // Weapons: L0 A = sword+dagger,  L0 B = 2H bow,  L1 A = pistol
                if (p.sword)  inv.assignWeaponToLoadout(p.sword, 0, /*toSetB=*/false, WeaponHand::Main, defs);
                if (p.dagger) inv.assignWeaponToLoadout(p.dagger, 0, /*toSetB=*/false, WeaponHand::Off, defs);
                if (p.bow2h)  inv.assignWeaponToLoadout(p.bow2h, 0, /*toSetB=*/true, WeaponHand::Main, defs);
                if (p.pistol) inv.assignWeaponToLoadout(p.pistol, 1, /*toSetB=*/false, WeaponHand::Main, defs);

                inv.setActiveLoadout(0);

                for (uint32_t k = 0; k < cfg.ops; ++k) {
                    auto total = inv.derivedStats(base, defs);
                    if (total.hp < 0) std::abort();
                    if ((k & 1)) (void)inv.quickSwapActiveSet(defs);

                    if ((k % 512) == 0) {
                        Inventory::PotionEffect fx{};
                        inv.usePotion(ConsumableKind::PotionHP, defs, fx);
                        inv.usePotion(ConsumableKind::PotionWill, defs, fx);
                    }
                }
                cycles_done.fetch_add(cfg.ops, std::memory_order_relaxed);
            }
            };

        for (uint32_t t = 0; t < threads; ++t) pool.emplace_back(worker, t);
        for (auto& th : pool) th.join();
        });
    std::cout << "[Phase 2] Equip/Loadouts/Cosmetics/Derived+Swap: " << t_ops << " s | "
        << (double(cycles_done.load()) / t_ops) << " cycles/sec\n";

    // -------- Phase 3: Serialize all inventories --------
    uint64_t bytes_total = 0;
    std::vector<std::vector<uint8_t>> blobs(invs.size());
    double t_ser = bench_seconds([&] {
        for (size_t i = 0; i < invs.size(); ++i) {
            invs[i]->serialize(blobs[i]);
            bytes_total += blobs[i].size();
        }
        });
    std::cout << "[Phase 3] Serialize: " << t_ser << " s | "
        << (double(invs.size()) / t_ser) << " invs/sec | "
        << (double(bytes_total) / (1024.0 * 1024.0)) << " MiB total\n";

    // -------- Phase 4: Deserialize into fresh objects --------
    std::vector<std::unique_ptr<Inventory>> invs2;
    invs2.reserve(cfg.inventories);
    double t_des = bench_seconds([&] {
        for (uint32_t i = 0; i < cfg.inventories; ++i) {
            auto inv = std::make_unique<Inventory>(1, i + 1);
            inv->deserialize(blobs[i].data(), blobs[i].size());
            invs2.emplace_back(std::move(inv));
        }
        });
    std::cout << "[Phase 4] Deserialize: " << t_des << " s | "
        << (double(invs2.size()) / t_des) << " invs/sec\n";

    // -------- Phase 5: Serialize (parallel) --------
    double t_ser_par = bench_seconds([&] {
        const uint32_t threads = std::max(1u, cfg.threads);
        const double avg_blob = blobs.empty() ? 0.0
            : (double)std::accumulate(blobs.begin(), blobs.end(), (uint64_t)0,
                [](uint64_t s, const std::vector<uint8_t>& b) { return s + (uint64_t)b.size(); })
            / (double)blobs.size();

        std::atomic<size_t> next{ 0 };
        const size_t CHUNK = 4096;

        std::vector<std::thread> pool;
        pool.reserve(threads);
        for (uint32_t t = 0; t < threads; ++t) {
            pool.emplace_back([&, avg_blob] {
                std::vector<uint8_t> tmp;
                if (avg_blob > 0.0) tmp.reserve((size_t)(avg_blob * 1.10));
                while (true) {
                    size_t start = next.fetch_add(CHUNK, std::memory_order_relaxed);
                    if (start >= invs.size()) break;
                    size_t end = std::min(start + CHUNK, invs.size());
                    for (size_t i = start; i < end; ++i) { tmp.clear(); invs[i]->serialize(tmp); }
                }
                });
        }
        for (auto& th : pool) th.join();
        });
    std::cout << "[Phase 5] Serialize (parallel): " << t_ser_par << " s | "
        << (double(invs.size()) / t_ser_par) << " invs/sec\n";

    // -------- Phase 6: SolarBurst micro-sim per style --------
    // Build a deterministic ring of targets at mixed radii around caster
    std::vector<std::pair<float, float>> targets;
    {
        const int rings = 8, perRing = 64;
        for (int r = 1; r <= rings; ++r) {
            float rad = 1.5f * r; // meters
            for (int i = 0; i < perRing; ++i) {
                float a = (float(i) / perRing) * 6.283185307f;
                targets.emplace_back(rad * std::cos(a), rad * std::sin(a));
            }
        }
    }
    const SBParams sb{ /*radius*/6.0f, /*knockbackSpeed*/12.0f, /*selfImmunity*/true };

    struct Agg { std::atomic<uint64_t> hits{ 0 }; std::atomic<double> impulse{ 0.0 }; std::atomic<uint64_t> invCount{ 0 }; };
    Agg melee, bow, gun;

    auto run_sb_for_active = [&](Inventory& inv, Agg& agg) {
        const auto wp = RF::Inv::GetActiveWeaponProfile(inv, defs);
        // Build a deterministic ring of targets at mixed radii around caster
        std::vector<std::pair<float, float>> targets;
        {
            const int rings = 8, perRing = 64;
            for (int r = 1; r <= rings; ++r) {
                float rad = 1.5f * r; // meters
                for (int i = 0; i < perRing; ++i) {
                    float a = (float(i) / perRing) * 6.283185307f;
                    targets.emplace_back(rad * std::cos(a), rad * std::sin(a));
                }
            }
        }
        const auto stats = SolarBurstSim(wp, sb, targets.data(), targets.size());
        agg.hits.fetch_add(stats.affected, std::memory_order_relaxed);
        agg.impulse.fetch_add(stats.impulseSum, std::memory_order_relaxed);
        agg.invCount.fetch_add(1, std::memory_order_relaxed);
        };

    double t_sb = bench_seconds([&] {
        std::vector<std::thread> pool;
        uint32_t threads = std::max(1u, cfg.threads);
        pool.reserve(threads);

        auto worker = [&](uint32_t tid) {
            for (uint32_t idx = tid; idx < cfg.inventories; idx += threads) {
                auto& inv = *invs[idx];

                // Melee (L0 SetA)
                inv.setActiveLoadout(0);
                // ensure SetA active
                while (inv.activeIsSetB()) inv.quickSwapActiveSet(defs);
                run_sb_for_active(inv, melee);

                // Bow (L2 SetA) if fixed → swap and run
                if (inv.getLoadout(0).setB.isFixed()) {
                    inv.setActiveLoadout(0);
                    // force B
                    if (!inv.activeIsSetB()) inv.quickSwapActiveSet(defs);
                    run_sb_for_active(inv, bow);
                }

                // Gun (L1 SetA) if present
                inv.setActiveLoadout(1);
                // ensure A
                while (inv.activeIsSetB()) inv.quickSwapActiveSet(defs);
                run_sb_for_active(inv, gun);
            }
            };

        for (uint32_t t = 0; t < threads; ++t) pool.emplace_back(worker, t);
        for (auto& th : pool) th.join();
        });

    auto pp = [&](const char* name, const Agg& a) {
        const uint64_t n = a.invCount.load();
        if (n == 0) { std::cout << name << ": 0 invs\n"; return; }
        const double avgHits = double(a.hits.load()) / n;
        const double avgImpulse = double(a.impulse.load()) / n;
        std::cout << name << ": invs=" << n << " | avgAffected=" << avgHits
            << " | avgImpulse=" << avgImpulse << "\n";
        };

    std::cout << "[Phase 6] SolarBurstSim: " << t_sb << " s | "
        << (double(cfg.inventories) / t_sb) << " invs/sec\n";
    pp("  Melee", melee);
    pp("  Bow  ", bow);
    pp("  Gun  ", gun);

    std::cout << "\nDone.\n";
    return 0;
}
