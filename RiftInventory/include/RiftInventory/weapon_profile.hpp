// weapon_profile.hpp
#pragma once
#include "inventory.hpp"

namespace RF::Inv {

    // A small, ability-facing view of the active weapon set
    struct WeaponProfile {
        bool         hasMain{ false };
        bool         hasOff{ false };
        WeaponClass  mainClass{ WeaponClass::Generic };
        WeaponClass  offClass{ WeaponClass::Generic };
        bool         mainTwoHanded{ false };
        bool         dualWield{ false };       // main+off and main not 2H
        bool         isRanged{ false };        // (Bow, Crossbow, Gun)
        float        flatPower{ 0.f };         // sum of weapon flats (main+off)
        float        flatHaste{ 0.f };
        float        flatDefense{ 0.f };
        float        flatHP{ 0.f };
        float        flatWill{ 0.f };
    };

    // Pulls current active weapon set (Loadout[L].A/B depending on activeSetB)
    inline WeaponProfile GetActiveWeaponProfile(const Inventory& inv,
        const ItemDefRegistry& defs)
    {
        WeaponProfile out{};
        const auto& L = inv.getLoadout(inv.activeLoadout());
        const auto& WS = inv.activeIsSetB() ? L.setB : L.setA;

        auto apply = [&](const std::optional<ItemInstance>& w, bool isMain) {
            if (!w) return;
            const auto* d = defs.get(w->def);
            if (!d || d->category != ItemCategory::Weapon) return;
            if (isMain) {
                out.hasMain = true;
                out.mainClass = d->weaponClass;
                out.mainTwoHanded = d->twoHanded;
            }
            else {
                out.hasOff = true;
                out.offClass = d->weaponClass;
            }
            out.flatPower += d->flat.power;
            out.flatHaste += d->flat.haste;
            out.flatDefense += d->flat.defense;
            out.flatHP += d->flat.hp;
            out.flatWill += d->flat.will;

            if (d->weaponClass == WeaponClass::Bow
                || d->weaponClass == WeaponClass::Crossbow
                || d->weaponClass == WeaponClass::Gun) {
                out.isRanged = true;
            }
            };

        apply(WS.mainHand, true);
        apply(WS.offHand, false);
        out.dualWield = out.hasMain && out.hasOff && !out.mainTwoHanded;
        return out;
    }

} // namespace RF::Inv
