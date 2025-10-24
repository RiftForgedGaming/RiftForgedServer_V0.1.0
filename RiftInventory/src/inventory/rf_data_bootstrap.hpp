#pragma once
#include <string>
#include <unordered_map>
#include <vector>
#include <fstream>
#include <filesystem>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <nlohmann/json.hpp>

#include "item_defs.hpp"
#include "inventory.hpp" // for ItemDefRegistry

namespace RF::Data {
    using json = nlohmann::json;
    namespace fs = std::filesystem;

    // ------- utility -------
    inline uint32_t Hash32(const std::string& s) { // FNV-1a
        uint32_t h = 2166136261u;
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        return h;
    }
    inline std::string ReadText(const fs::path& p) {
        std::ifstream f(p); if (!f) throw std::runtime_error("open fail: " + p.string());
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    inline json ReadJson(const fs::path& p) { return json::parse(ReadText(p)); }

    // ------- enums from strings -------
    inline RF::Inv::ItemCategory Cat(const std::string& s) {
        using C = RF::Inv::ItemCategory;
        if (s == "Armor") return C::Armor; if (s == "Weapon") return C::Weapon;
        if (s == "Consumable") return C::Consumable; if (s == "Cosmetic") return C::Cosmetic;
        return C::Unknown;
    }
    inline RF::Inv::Rarity RarityOf(const std::string& s) {
        using R = RF::Inv::Rarity;
        if (s == "Uncommon") return R::Uncommon; if (s == "Rare") return R::Rare;
        if (s == "Epic") return R::Epic; if (s == "Legendary") return R::Legendary;
        return R::Common;
    }
    inline RF::Inv::WeaponClass Wc(const std::string& s) {
        using W = RF::Inv::WeaponClass;
        if (s == "Melee") return W::Melee; if (s == "Bow") return W::Bow;
        if (s == "Crossbow") return W::Crossbow; if (s == "Gun") return W::Gun;
        if (s == "Staff") return W::Staff; return W::Generic;
    }
    inline RF::Inv::Slot ArmorSlotOf(const std::string& s) {
        using S = RF::Inv::Slot;
        if (s == "Head") return S::Head; if (s == "Chest") return S::Chest; if (s == "Legs") return S::Legs;
        if (s == "Arms") return S::Arms; if (s == "Hands") return S::Hands; if (s == "Feet") return S::Feet;
        if (s == "Accessory1") return S::Accessory1; if (s == "Accessory2") return S::Accessory2;
        return S::None;
    }

    // ------- data defs (only what we need for v0/v1) -------
    struct Rail { float minPct{ 0 }, maxPct{ 0 }; };
    struct TrackDef { std::string id; std::string slot; std::string stat; Rail rail; };

    struct ComponentDef {
        std::string id, name, slot;                  // slot: P1|P2|P3
        std::vector<std::string> allowedTracks;      // track ids
        struct { float power = 0, stability = 0; } base; // tiny biases
    };

    struct ShellDef {
        std::string id, name, wclass; bool twoHanded{ false };
        std::string p1, p2, p3; // component ids
    };

    struct EffectDef { std::string id; json payload; };

    struct Durability {
        struct Band { int min; std::vector<json> penalties; };
        std::vector<Band> bands;
    };

    struct DataRegistry {
        // keyed by data id strings: "T:*", "C:*", "W:*", "E:*"
        std::unordered_map<std::string, TrackDef>   tracks;
        std::unordered_map<std::string, ComponentDef> components;
        std::unordered_map<std::string, ShellDef>   shells;
        std::unordered_map<std::string, EffectDef>  effects;
        Durability durability;

        // helpers
        const TrackDef* Track(const std::string& id) const {
            auto it = tracks.find(id); return it == tracks.end() ? nullptr : &it->second;
        }
        const ComponentDef* Comp(const std::string& id) const {
            auto it = components.find(id); return it == components.end() ? nullptr : &it->second;
        }
        const ShellDef* Shell(const std::string& id) const {
            auto it = shells.find(id); return it == shells.end() ? nullptr : &it->second;
        }
    };

    // ------- loaders -------
    inline void LoadTracks(const fs::path& file, DataRegistry& D) {
        auto j = ReadJson(file);
        for (auto& t : j["tracks"]) {
            TrackDef x;
            x.id = t.at("id").get<std::string>();
            x.slot = t.at("slot").get<std::string>();
            x.stat = t.at("stat").get<std::string>();
            x.rail.minPct = t.at("rail").at("min").get<float>();
            x.rail.maxPct = t.at("rail").at("max").get<float>();
            D.tracks[x.id] = std::move(x);
        }
    }
    inline void LoadComponents(const fs::path& file, DataRegistry& D) {
        auto j = ReadJson(file);
        for (auto& c : j["components"]) {
            ComponentDef x;
            x.id = c.at("id").get<std::string>();
            x.name = c.at("name").get<std::string>();
            x.slot = c.at("slot").get<std::string>();
            if (c.contains("allowed")) for (auto& a : c["allowed"]) x.allowedTracks.push_back(a.get<std::string>());
            if (c.contains("base")) {
                x.base.power = c["base"].value("power", 0.0f);
                x.base.stability = c["base"].value("stability", 0.0f);
            }
            D.components[x.id] = std::move(x);
        }
    }
    inline void LoadShells(const fs::path& file, DataRegistry& D) {
        auto j = ReadJson(file);
        for (auto& s : j["shells"]) {
            ShellDef x;
            x.id = s.at("id").get<std::string>();
            x.name = s.at("name").get<std::string>();
            x.wclass = s.at("class").get<std::string>();
            x.twoHanded = s.value("twoHanded", false);
            x.p1 = s.at("defaults").at("p1").get<std::string>();
            x.p2 = s.at("defaults").at("p2").get<std::string>();
            x.p3 = s.at("defaults").at("p3").get<std::string>();
            D.shells[x.id] = std::move(x);
        }
    }
    inline void LoadEffects(const fs::path& file, DataRegistry& D) {
        auto j = ReadJson(file);
        for (auto& e : j["effects"]) {
            EffectDef x;
            x.id = e.at("id").get<std::string>();
            x.payload = e;
            D.effects[x.id] = std::move(x);
        }
    }
    inline void LoadDurability(const fs::path& file, DataRegistry& D) {
        auto j = ReadJson(file);
        D.durability.bands.clear();
        for (auto& b : j["bands"]) {
            Durability::Band x;
            x.min = b.at("min").get<int>();
            if (b.contains("penalties")) for (auto& p : b["penalties"]) x.penalties.push_back(p);
            D.durability.bands.push_back(std::move(x));
        }
    }

    // Items loader: upserts into your ItemDefRegistry
    inline void LoadItems(const fs::path& file, RF::Inv::ItemDefRegistry& reg) {
        auto j = ReadJson(file);
        for (auto& it : j["items"]) {
            RF::Inv::ItemDef d;
            d.id = it.at("id").get<RF::Inv::ItemDefId>();
            d.name = it.value("name", std::string("Item ") + std::to_string(d.id));
            d.category = Cat(it.value("category", "Unknown"));
            d.rarity = RarityOf(it.value("rarity", "Common"));
            d.weaponClass = Wc(it.value("weaponClass", "Generic"));
            d.twoHanded = it.value("twoHanded", false);
            if (it.contains("armorSlot")) d.armorSlot = ArmorSlotOf(it["armorSlot"].get<std::string>());
            if (it.contains("flat")) {
                auto f = it["flat"];
                d.flat.hp = f.value("hp", 0.0f);
                d.flat.will = f.value("will", 0.0f);
                d.flat.power = f.value("power", 0.0f);
                d.flat.defense = f.value("defense", 0.0f);
                d.flat.haste = f.value("haste", 0.0f);
            }
            d.isWillStarter = it.value("isWillStarter", false);
            d.willPowerScalar = it.value("willPowerScalar", 1.0f);
            d.willSpeedScalar = it.value("willSpeedScalar", 1.0f);
            d.willStabilityScalar = it.value("willStabilityScalar", 1.0f);
            if (it.contains("builtinEffectId")) {
                // items.json uses string ids like "E:WILLFUL_SURGE" — hash them to uint32
                d.builtinEffectId = Hash32(it["builtinEffectId"].get<std::string>());
            }
            d.shellId = it.value("shell", "");
            reg.upsert(std::move(d));
        }
    }

    // Load all v0/v1 files from a baseDir (e.g., "./release/data")
    inline void LoadAll(const std::string& baseDir, DataRegistry& D, RF::Inv::ItemDefRegistry& reg) {
        fs::path root(baseDir);
        LoadTracks(root / "tracks/modifier_tracks.json", D);
        LoadComponents(root / "components/components.json", D);
        LoadShells(root / "weapons/shells.json", D);
        LoadEffects(root / "effects/effects.json", D);
        LoadDurability(root / "durability/bands.json", D);
        LoadItems(root / "items/items.json", reg);
        // (Recipes, benches, particles can be added the same way when you’re ready)
    }

    // ------- “Of Will” helper (build 3 components with all Rank-1 mods) -------
    struct ModAtom { std::string trackId; float valuePct; uint8_t rank; };
    struct CompInstance {
        std::string defId;              // "C:*"
        uint8_t R = 0, S = 0, G = 0, Vd = 0, V = 100, X = 0; // pure Void preview
        std::vector<ModAtom> mods;      // atoms applied
    };
    struct WeaponComponents { CompInstance p1, p2, p3; };

    inline WeaponComponents BuildWillPreview(const RF::Inv::ItemDef& item, const DataRegistry& D) {
        WeaponComponents out{};
        const auto* sh = D.Shell(item.shellId);
        if (!sh) throw std::runtime_error("Shell not found: " + item.shellId);

        auto fill = [&](const std::string& cid)->CompInstance {
            const auto* c = D.Comp(cid);
            if (!c) throw std::runtime_error("Comp not found: " + cid);
            CompInstance ci; ci.defId = cid; ci.V = 100;
            for (auto& tid : c->allowedTracks) {
                const auto* t = D.Track(tid);
                if (!t) continue;
                float v = (t->rail.maxPct > 0 ? std::min(5.0f, t->rail.maxPct)   // +5% or rail cap
                    : std::max(-5.0f, t->rail.minPct) // -5% recoil etc.
                    );
                ci.mods.push_back({ tid, v, /*rank*/1 });
            }
            return ci;
            };
        out.p1 = fill(sh->p1); out.p2 = fill(sh->p2); out.p3 = fill(sh->p3);
        return out;
    }

} // namespace RF::Data
