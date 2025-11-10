// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <optional>
#include <unordered_map>
#include <string_view>

namespace RFMon {

    inline constexpr uint32_t StableId(std::string_view s) noexcept {
        uint32_t h = 2166136261u;
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        return h;
    }

    // ---------------- Elements / Power ----------------
    enum class Element : uint8_t { Solar = 0, Glacial = 1, Verdant = 2, Rift = 3 };

    enum class VoidState : uint8_t {
        None = 0,      // pure elemental(s)
        VoidSingle,    // one element + void corruption
        VoidDual,      // two elements + void corruption
        PureVoid       // no elemental origin
    };

    // A compact “power source” descriptor
    struct Power {
        // 0..2 elements allowed (0 only when PureVoid)
        std::array<Element, 2> elements{};
        uint8_t numElements{ 0 };            // 0,1,2
        VoidState voidState{ VoidState::None };
    };

    // ---------------- Species / Archetype ----------------
    enum class Species : uint8_t {
        Beastkin = 0, Constructs = 1, Humanoids = 2, Aberrations = 3, Spectrals = 4, Colossi = 5
    };

    enum class Archetype : uint8_t {
        Shattered = 0, Normal, Elite, Voidtht_Named, WorldGeneral, DungeonBoss,
        DungeonMob, RaidBoss, RaidMob, Special
    };

    // Optional size bucket to drive physics/animation toggles
    enum class SizeClass : uint8_t { Small = 0, Medium, Large, Colossus };

    // ---------------- Definition ----------------
    struct MonsterDef {
        // ids/tags
        std::string id;           // “SUNFANG_DRAKE_T1”
        std::string name;         // “Sunfang Drake”
        uint32_t    sid{ 0 };       // StableId(id)

        // classification
        Archetype archetype{};
        Power     power{};
        Species   species{};

        // game knobs
        std::pair<uint16_t, uint16_t> levelRange{ 1,5 };
        SizeClass size{ SizeClass::Medium };
        std::string aiPreset;                 // e.g., "drake_melee", "ranger_glacial"
        std::vector<std::string> spawnTags;   // biome/region/faction tags
        std::vector<std::string> lootTags;    // tables: “beast_low”, “void_rare”, etc.

        // base stats (pre-multipliers)
        float baseHP{ 100.f };
        float baseDPS{ 10.f };
        float baseArmor{ 0.f };
        float baseWill{ 0.f };

        // per-def local multipliers (optional fine-tune; 1.0 = neutral)
        float hpMul{ 1.f };
        float dpsMul{ 1.f };
        float armorMul{ 1.f };
        float willMul{ 1.f };
    };

    // -------------- Balancing tables (archetype/type) --------------
    struct ArchetypeMul { float hp = 1, dps = 1, armor = 1, will = 1; };
    struct PowerMul { float hp = 1, dps = 1, armor = 1, will = 1; };

    struct Tuning {
        // Reasonable defaults; tune live without recompile by loading from JSON later if you want.
        std::unordered_map<Archetype, ArchetypeMul> arch{
            {Archetype::Shattered,     {0.70f, 0.70f, 0.75f, 0.70f}},
            {Archetype::Normal,        {1.00f, 1.00f, 1.00f, 1.00f}},
            {Archetype::Elite,         {2.20f, 1.60f, 1.50f, 1.20f}},
            {Archetype::Voidtht_Named, {3.00f, 2.00f, 1.80f, 1.50f}},
            {Archetype::WorldGeneral,  {4.00f, 2.80f, 2.20f, 2.00f}},
            {Archetype::DungeonBoss,   {5.00f, 3.20f, 2.40f, 2.50f}},
            {Archetype::DungeonMob,    {1.30f, 1.10f, 1.05f, 1.00f}},
            {Archetype::RaidBoss,      {10.0f, 4.00f, 3.00f, 3.00f}},
            {Archetype::RaidMob,       {2.50f, 1.60f, 1.30f, 1.30f}},
            {Archetype::Special,       {3.50f, 2.40f, 1.80f, 2.20f}},
        };

        // Power influences (elemental vs void). Add nuance later per-element if desired.
        std::unordered_map<VoidState, PowerMul> vmul{
            {VoidState::None,       {1.00f, 1.00f, 1.00f, 1.00f}},
            {VoidState::VoidSingle, {1.20f, 1.10f, 1.05f, 1.15f}},
            {VoidState::VoidDual,   {1.35f, 1.25f, 1.10f, 1.25f}},
            {VoidState::PureVoid,   {1.60f, 1.40f, 1.20f, 1.50f}},
        };
    };

    // Effective stat calculator (base × def mul × archetype × void)
    struct StatBlock { float hp, dps, armor, will; };
    inline StatBlock ComputeStats(const MonsterDef& d, const Tuning& t) {
        const auto& am = t.arch.at(d.archetype);
        const auto& pm = t.vmul.at(d.power.voidState);
        return {
            d.baseHP * d.hpMul * am.hp * pm.hp,
            d.baseDPS * d.dpsMul * am.dps * pm.dps,
            d.baseArmor * d.armorMul * am.armor * pm.armor,
            d.baseWill * d.willMul * am.will * pm.will
        };
    }

    // -------------- Parsing helpers --------------
    Archetype ParseArchetype(const std::string& s);
    Species   ParseSpecies(const std::string& s);
    Element   ParseElement(const std::string& s);
    VoidState ParseVoidState(const std::string& s);

    // -------------- Loading --------------
    struct MonsterDB {
        std::vector<MonsterDef> defs;
        // helper lookups
        std::unordered_map<uint32_t, size_t> bySid;

        const MonsterDef* findBySid(uint32_t sid) const {
            auto it = bySid.find(sid); return (it == bySid.end()) ? nullptr : &defs[it->second];
        }
    };

    bool LoadMonstersFromJsonFile(const char* path, MonsterDB& out, std::string* err);

} // namespace RFMon
