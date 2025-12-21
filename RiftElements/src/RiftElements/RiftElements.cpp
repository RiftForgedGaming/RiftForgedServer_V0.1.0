// File: RiftElements/src/RiftElements/RiftElements.cpp
// Scope: Tier-2 gating only (Elements -> Ores/Organics; Ores/Organics -> Bars/Planks/Resins).
// No triads, no T3+ alloys, no overload here.

#include "pch.h"
#include "../../include/RiftElements/RiftElements.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <mutex>
#include <shared_mutex>

#if defined(RIFTELEMENTS_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
using nlohmann::json;
#endif

namespace RiftElements {

    // ------------------------ small helpers ------------------------

    static inline uint64_t HashMix(uint64_t h, uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    static inline uint64_t KeyMatter(ElementId e, Catalyst c) {
        return (uint64_t(e) << 8) | uint64_t(static_cast<uint8_t>(c));
    }

    static inline uint64_t KeyRefine(MaterialId a, MaterialId b, Catalyst c) {
        const uint64_t lo = std::min<uint64_t>(a, b);
        const uint64_t hi = std::max<uint64_t>(a, b);
        // [lo:32][hi:32][cat:8] packed into 72 bits, so we pack as:
        // key = ((lo<<32)|hi) then shift 8 and OR cat
        const uint64_t pair = (lo << 32) | hi;
        return (pair << 8) | uint64_t(static_cast<uint8_t>(c));
    }


    static inline bool StationAllowed_T2Fusion(const std::string& st) {
        // match stations_v1.json "SMELT"
        return (st == "SMELT" || st == "Smelter" || st == "Smelter/Refinery");
    }
    static inline bool StationAllowed_T2Refine(const std::string& st) {
        // match stations_v1.json "FORGE"
        return (st == "FORGE" || st == "Town Forge" || st == "Forge");
    }

    // ------------------------ Registry ------------------------

    void Registry::clear() {
        std::unique_lock lk(mtx_);
        materials_.clear();
        matter_.clear();
        refine_.clear();
        ver_++;
    }

    void Registry::addMaterialDef(const MaterialDef& d) {
        std::unique_lock lk(mtx_);
        materials_[d.id] = d;
        ver_++;
    }

    void Registry::addMatterRecipe(const T2MatterRecipe& r) {
        std::unique_lock lk(mtx_);
        matter_[KeyMatter(r.in_element, r.catalyst)] = r.out_id;
        ver_++;
    }

    void Registry::addRefineRecipe(const T2RefineRecipe& r) {
        std::unique_lock lk(mtx_);
        refine_[KeyRefine(r.in_a, r.in_b, r.catalyst)] = r.out_id;
        ver_++;
    }

    const MaterialDef* Registry::get(MaterialId id) const {
        std::shared_lock lk(mtx_);
        auto it = materials_.find(id);
        return (it == materials_.end()) ? nullptr : &it->second;
    }

    std::optional<MaterialId> Registry::matterOut(ElementId e, Catalyst c) const {
        std::shared_lock lk(mtx_);
        auto it = matter_.find(KeyMatter(e, c));
        if (it == matter_.end()) return std::nullopt;
        return it->second;
    }

    std::optional<MaterialId> Registry::refineOut(MaterialId a, MaterialId b, Catalyst c) const {
        std::shared_lock lk(mtx_);
        auto it = refine_.find(KeyRefine(a, b, c));
        if (it == refine_.end()) return std::nullopt;
        return it->second;
    }

    uint64_t Registry::versionHash() const {
        std::shared_lock lk(mtx_);
        uint64_t h = 1469598103934665603ull;
        h = HashMix(h, materials_.size());
        h = HashMix(h, matter_.size());
        h = HashMix(h, refine_.size());
        size_t n = 0;
        for (auto& kv : matter_) { h = HashMix(h, kv.first ^ (uint64_t)kv.second); if (++n > 8) break; }
        n = 0;
        for (auto& kv : refine_) { h = HashMix(h, kv.first ^ (uint64_t)kv.second); if (++n > 8) break; }
        return h;
    }

    void Registry::swapIn(Registry&& other) {
        if (this == &other) return;
        std::unique_lock lk(mtx_);
        materials_.swap(other.materials_);
        matter_.swap(other.matter_);
        refine_.swap(other.refine_);
        ver_++;
    }

    // ------------------------ Engine ------------------------

    std::pair<Status, std::optional<MaterialId>>
        Engine::previewMatter(ElementId elem, Catalyst cat, const GateContext& g) const {
        // Station + RL gates per your stations_v1: RL >= 10 for T2
        if (!StationAllowed_T2Fusion(g.station)) return { Status::STATION_FORBIDDEN, std::nullopt };
        if (g.resonanceLevel < 10)               return { Status::RL_FORBIDDEN,     std::nullopt };

        auto out = reg_->matterOut(elem, cat);
        if (!out) return { Status::UNKNOWN_RECIPE, std::nullopt };
        return { Status::OK, out };
    }

    std::pair<Status, std::optional<MaterialId>>
        Engine::previewRefine(MaterialId a, MaterialId b, Catalyst cat, const GateContext& g) const {
        if (!StationAllowed_T2Refine(g.station)) return { Status::STATION_FORBIDDEN, std::nullopt };
        if (g.resonanceLevel < 20)               return { Status::RL_FORBIDDEN,     std::nullopt };

        auto out = reg_->refineOut(a, b, cat);
        if (!out) return { Status::UNKNOWN_RECIPE, std::nullopt };
        return { Status::OK, out };
    }

    Status Engine::fuseElementToMatter(IMaterialBank& bank, ElementId elem, Catalyst cat,
        const GateContext& g, int costPerUnitElem,
        MaterialId& out)
    {
        auto [st, prev] = previewMatter(elem, cat, g);
        if (st != Status::OK) return st;

        // Need two identical elements
        const int need = 2 * std::max(1, costPerUnitElem);
        if (bank.countElement(elem) < need) return Status::INSUFFICIENT_INPUT;

        // Consume & grant
        if (!bank.consumeElement(elem, need)) return Status::BANK_ERROR;

        if (!bank.grantMaterial(*prev, 1)) {
            // best-effort rollback
            (void)bank.consumeElement(elem, -need);
            return Status::BANK_ERROR;
        }
        out = *prev;
        return Status::OK;
    }

    Status Engine::refineToStock(IMaterialBank& bank, MaterialId a, MaterialId b, Catalyst cat,
        const GateContext& g, int costPerUnitEach,
        MaterialId& out)
    {
        auto [st, prev] = previewRefine(a, b, cat, g);
        if (st != Status::OK) return st;

        const int needA = std::max(1, costPerUnitEach);
        const int needB = std::max(1, costPerUnitEach);

        if (a == b) {
            const int have = bank.countMaterial(a);
            if (have < (needA + needB)) return Status::INSUFFICIENT_INPUT;
        }
        else {
            if (bank.countMaterial(a) < needA || bank.countMaterial(b) < needB)
                return Status::INSUFFICIENT_INPUT;
        }

        // consume + grant (with rollback) as before…
        if (!bank.consumeMaterial(a, needA)) return Status::BANK_ERROR;
        if (!bank.consumeMaterial(b, needB)) {
            (void)bank.consumeMaterial(a, -needA);
            return Status::BANK_ERROR;
        }
        if (!bank.grantMaterial(*prev, 1)) {
            (void)bank.consumeMaterial(a, -needA);
            (void)bank.consumeMaterial(b, -needB);
            return Status::BANK_ERROR;
        }
        out = *prev;
        return Status::OK;
    }


    // ------------------------ JSON loader (optional) ------------------------

#if defined(RIFTELEMENTS_ENABLE_JSON)

// Utility: stable numeric id from string
    static inline uint32_t IdFromStr(const std::string& s) {
        return static_cast<uint32_t>(std::hash<std::string>{}(s));
    }

    static inline bool ToCatalyst(const std::string& s, Catalyst& out) {
        if (s == "SOL" || s == "Solar") { out = Catalyst::SOL; return true; }
        if (s == "VER" || s == "Verdant") { out = Catalyst::VER; return true; }
        if (s == "GLA" || s == "Glacial") { out = Catalyst::GLA; return true; }
        if (s == "RIF" || s == "Rift") { out = Catalyst::RIF; return true; }
        return false;
    }

    static MaterialKind InferKindFromId(const std::string& id) {
        // Convention from bars_v1.json draft:
        //  ORE_*  -> Ore
        //  ORG_*  -> Organic
        //  BAR_*  -> Bar
        //  PLANK_*-> Plank
        //  CMP_*  -> Resin/Composite (treat Resin as Resin here)
        if (id.rfind("ORE_", 0) == 0) return MaterialKind::Ore;
        else if (id.rfind("ORG_", 0) == 0) return MaterialKind::Organic;
        else if (id.rfind("BAR_", 0) == 0) return MaterialKind::Bar;
        else if (id.rfind("PLANK_", 0) == 0) return MaterialKind::Plank;
        else if (id.rfind("CMP_", 0) == 0) return MaterialKind::Resin;
        return MaterialKind::Bar; // default
    }

    bool LoadT2FromJson(Registry& reg,
        const std::string& elements_v1_json_path,
        const std::string& bars_v1_json_path)
    {
        Registry tmp; // build in temp, then swapIn

        // --- Load elements_v1.json -> elements as MaterialDef(kind=Element, tier=1)
        {
            std::ifstream f(elements_v1_json_path);
            if (!f) { std::cerr << "[elements] open failed: " << elements_v1_json_path << "\n"; return false; }
            json j;
            try { f >> j; }
            catch (const std::exception& e) {
                std::cerr << "[elements] parse error: " << e.what() << "\n"; return false;
            }
            if (!j.contains("triads") || !j["triads"].is_array()) {
                std::cerr << "[elements] missing triads[]\n"; return false;
            }
            // Build element defs from their "id"/"name"/"types"
            for (auto& e : j["triads"]) {
                if (!e.contains("id")) continue;
                std::string idStr = e["id"].get<std::string>();   // e.g., "ELM_IRON"
                std::string nm = e.value("name", idStr);
                MaterialDef d;
                d.id = IdFromStr(idStr);
                d.name = nm;
                d.kind = MaterialKind::Element;
                d.tier = 1;
                if (e.contains("types")) {
                    for (auto& t : e["types"]) d.type_tags.push_back(t.get<std::string>());
                }
                tmp.addMaterialDef(d);
            }
        }

        // --- Load bars_v1.json -> T2 recipes + material defs for outputs (tier=2)
        {
            std::ifstream f(bars_v1_json_path);
            if (!f) { std::cerr << "[bars] open failed: " << bars_v1_json_path << "\n"; return false; }
            json j;
            try { f >> j; }
            catch (const std::exception& e) {
                std::cerr << "[bars] parse error: " << e.what() << "\n"; return false;
            }

            // t2_matter: { "in": { "elements":[ "ELM_IRON","ELM_IRON" ], "catalyst":"SOL" }, "out":"ORE_IRON_T2" }
            if (j.contains("t2_matter") && j["t2_matter"].is_array()) {
                for (auto& r : j["t2_matter"]) {
                    if (!r.contains("in") || !r.contains("out")) continue;
                    auto& in = r["in"];
                    if (!in.contains("elements") || !in["elements"].is_array() || in["elements"].size() != 2) {
                        std::cerr << "[bars] bad t2_matter.in.elements (need two same)\n"; return false;
                    }
                    std::string e0 = in["elements"][0].get<std::string>();
                    std::string e1 = in["elements"][1].get<std::string>();
                    if (e0 != e1) { std::cerr << "[bars] t2_matter requires same element twice\n"; return false; }
                    std::string catStr = in.value("catalyst", "SOL");
                    Catalyst cat{};
                    if (!ToCatalyst(catStr, cat)) { std::cerr << "[bars] bad catalyst in t2_matter: " << catStr << "\n"; return false; }

                    std::string outIdStr = r["out"].get<std::string>();
                    MaterialId outId = IdFromStr(outIdStr);

                    // recipe
                    T2MatterRecipe rec{};
                    rec.in_element = IdFromStr(e0);
                    rec.catalyst = cat;
                    rec.out_id = outId;
                    tmp.addMatterRecipe(rec);

                    // create output material def if missing
                    MaterialDef d{};
                    d.id = outId;
                    d.name = outIdStr;
                    d.kind = InferKindFromId(outIdStr); // Ore or Organic
                    d.tier = 2;
                    tmp.addMaterialDef(d);
                }
            }

            // t2_refine: ore+ore -> bar (SOL) OR organic+organic -> plank/resin (VER)
            if (j.contains("t2_refine") && j["t2_refine"].is_array()) {
                for (auto& r : j["t2_refine"]) {
                    if (!r.contains("in") || !r.contains("out")) continue;
                    auto& in = r["in"];
                    bool isOre = in.contains("ores");
                    bool isOrg = in.contains("organics");
                    if (!isOre && !isOrg) { std::cerr << "[bars] t2_refine needs ores[] or organics[]\n"; return false; }

                    const json* arr = nullptr;
                    if (isOre) arr = &in["ores"];
                    else       arr = &in["organics"];

                    if (!arr->is_array() || arr->size() != 2) {
                        std::cerr << "[bars] t2_refine inputs must be array of 2\n"; return false;
                    }
                    std::string aStr = (*arr)[0].get<std::string>();
                    std::string bStr = (*arr)[1].get<std::string>();

                    std::string catStr = r["in"].value("catalyst", isOre ? "SOL" : "VER");
                    Catalyst cat{};
                    if (!ToCatalyst(catStr, cat)) { std::cerr << "[bars] bad catalyst in t2_refine: " << catStr << "\n"; return false; }

                    std::string outStr = r["out"].get<std::string>();

                    T2RefineRecipe rec{};
                    rec.in_a = IdFromStr(aStr);
                    rec.in_b = IdFromStr(bStr);
                    rec.catalyst = cat;
                    rec.out_id = IdFromStr(outStr);
                    tmp.addRefineRecipe(rec);

                    // def for output
                    MaterialDef d{};
                    d.id = rec.out_id;
                    d.name = outStr;
                    d.kind = InferKindFromId(outStr); // Bar/Plank/Resin
                    d.tier = 2;
                    tmp.addMaterialDef(d);
                }
            }
        }

        // Swap registry in atomically
        reg.swapIn(std::move(tmp));
        return true;
    }

#else

    bool LoadT2FromJson(Registry&, const std::string&, const std::string&) {
        std::cerr << "[elements] JSON loader disabled; define RIFTELEMENTS_ENABLE_JSON\n";
        return false;
    }

#endif // RIFTELEMENTS_ENABLE_JSON

} // namespace RiftElements
