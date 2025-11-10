// RiftCraft.cpp
// T3+ chemistry (RiftForged elements/resins, alloy/composite bonds, super/hyper/divine mixes)
// + deterministic component fusion (part->part). No assembly here.

#include "pch.h"
#include "../../include/RiftCrafting/RiftCrafting.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <iostream>

#if defined(RIFTCRAFT_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
using nlohmann::json;
#endif

namespace RiftCraft {

    // ---------- Impl & helpers ----------

    static inline uint64_t hashMix(uint64_t h, uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }

    static inline uint32_t idFromStr(const std::string& s) {
        return static_cast<uint32_t>(std::hash<std::string>{}(s));
    }

    static inline std::string normCat(const std::string& c) {
        std::string r; r.reserve(c.size());
        for (char ch : c) r.push_back((char)std::toupper((unsigned char)ch));
        return r;
    }

    struct Registry::Impl {
        // T3: key = (sorted core particle tuple joined + '#' + voidCount)
        std::unordered_map<std::string, MaterialId> t3_map;

        // T4: key = baseId << 32 | rfeId
        std::unordered_map<uint64_t, MaterialId> t4_bonds;

        // Mixes (T5/T6/T7): key = sorted material ids joined + '|' + catalyst
        std::unordered_map<std::string, MaterialId> mix_map;

        // Component fusion: key = (min(partA,partB) << 32) ^ max(partA,partB)
        std::unordered_map<uint64_t, PartId> fuse_map;

        mutable std::shared_mutex mtx;
        uint64_t ver{ 0 };
    };

    void Registry::clear() {
        if (!impl_) impl_ = new Impl();
        std::unique_lock lk(impl_->mtx);
        impl_->t3_map.clear();
        impl_->t4_bonds.clear();
        impl_->mix_map.clear();
        impl_->fuse_map.clear();
        impl_->ver++;
    }

    uint64_t Registry::versionHash() const {
        if (!impl_) return 0;
        std::shared_lock lk(impl_->mtx);
        uint64_t h = 1469598103934665603ULL;
        h = hashMix(h, impl_->t3_map.size());
        h = hashMix(h, impl_->t4_bonds.size());
        h = hashMix(h, impl_->mix_map.size());
        h = hashMix(h, impl_->fuse_map.size());
        return h;
    }

    void Registry::swapIn(Registry&& other) {
        if (!impl_) impl_ = new Impl();
        std::unique_lock lk(impl_->mtx);
        impl_->t3_map.swap(other.impl_->t3_map);
        impl_->t4_bonds.swap(other.impl_->t4_bonds);
        impl_->mix_map.swap(other.impl_->mix_map);
        impl_->fuse_map.swap(other.impl_->fuse_map);
        impl_->ver++;
    }

    // ----- preview/mapping accessors -----

    static std::string makeT3Key(const std::vector<std::string>& core, int voi) {
        std::vector<std::string> c = core;
        for (auto& s : c) for (auto& ch : s) ch = (char)std::toupper((unsigned char)ch);
        std::sort(c.begin(), c.end());
        std::string k;
        for (size_t i = 0; i < c.size(); ++i) { if (i) k.push_back('+'); k += c[i]; }
        k.push_back('#'); k += std::to_string(voi);
        return k;
    }
    static std::string makeMixKey(const std::vector<MaterialId>& ids, const std::string& cat) {
        std::vector<MaterialId> v = ids;
        std::sort(v.begin(), v.end());
        std::string k;
        for (size_t i = 0; i < v.size(); ++i) { if (i) k.push_back('+'); k += std::to_string(v[i]); }
        k.push_back('|'); k += normCat(cat);
        return k;
    }

    std::optional<MaterialId>
        Registry::t3_riftforged_out(const std::vector<std::string>& coreParticles, int voidPlusUnits) const {
        if (!impl_) return std::nullopt;
        auto key = makeT3Key(coreParticles, voidPlusUnits);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->t3_map.find(key);
        if (it == impl_->t3_map.end()) return std::nullopt;
        return it->second;
    }

    std::optional<MaterialId>
        Registry::t4_bond_out(MaterialId base, MaterialId rfe) const {
        if (!impl_) return std::nullopt;
        uint64_t key = (uint64_t(base) << 32) | uint64_t(rfe);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->t4_bonds.find(key);
        if (it == impl_->t4_bonds.end()) return std::nullopt;
        return it->second;
    }

    std::optional<MaterialId>
        Registry::mix_out(const std::vector<MaterialId>& inBars, const std::string& catalyst) const {
        if (!impl_) return std::nullopt;
        auto key = makeMixKey(inBars, catalyst);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->mix_map.find(key);
        if (it == impl_->mix_map.end()) return std::nullopt;
        return it->second;
    }

    std::optional<PartId>
        Registry::fuse_part_out(PartId a, PartId b) const {
        if (!impl_) return std::nullopt;
        uint64_t lo = std::min<uint64_t>(a, b);
        uint64_t hi = std::max<uint64_t>(a, b);
        uint64_t key = (hi << 32) ^ lo;
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->fuse_map.find(key);
        if (it == impl_->fuse_map.end()) return std::nullopt;
        return it->second;
    }

    // ----- JSON loader -----

#if defined(RIFTCRAFT_ENABLE_JSON)

    bool Registry::loadFromJson(const std::string& bars_v1_path,
        const std::string& comp_fusion_path)
    {
        Registry tmp;
        tmp.clear();

        // bars_v1.json with t3_riftforged_elements / t4_alloy_bonds / t5_superalloy / t6_hyperalloy / t7_divine
        {
            std::ifstream f(bars_v1_path);
            if (!f) { std::cerr << "[RiftCraft] open failed: " << bars_v1_path << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) {
                std::cerr << "[RiftCraft] parse error: " << e.what() << "\n"; return false;
            }

            // T3
            if (j.contains("t3_riftforged_elements") && j["t3_riftforged_elements"].is_array()) {
                for (auto& x : j["t3_riftforged_elements"]) {
                    const auto& in = x.at("in");
                    std::vector<std::string> core = in.at("core").get<std::vector<std::string>>();
                    int voi = in.value("void_plus", 1);
                    std::string outStr = x.at("out").get<std::string>();
                    MaterialId outId = idFromStr(outStr);
                    auto key = makeT3Key(core, voi);
                    tmp.impl_->t3_map[key] = outId;
                }
            }
            // T4
            if (j.contains("t4_alloy_bonds") && j["t4_alloy_bonds"].is_array()) {
                for (auto& x : j["t4_alloy_bonds"]) {
                    MaterialId base = 0, rfe = 0, out = 0;
                    if (x.contains("in")) {
                        const auto& in = x["in"];
                        if (in.contains("ore")) base = idFromStr(in["ore"].get<std::string>());
                        if (in.contains("plank")) base = idFromStr(in["plank"].get<std::string>());
                        if (in.contains("rfe")) rfe = idFromStr(in["rfe"].get<std::string>());
                        if (in.contains("rfr")) rfe = idFromStr(in["rfr"].get<std::string>()); // alt key for resin
                    }
                    out = idFromStr(x.at("out").get<std::string>());
                    uint64_t key = (uint64_t(base) << 32) | uint64_t(rfe);
                    tmp.impl_->t4_bonds[key] = out;
                }
            }
            // T5/T6/T7 generic mixes
            auto ingestMix = [&](const char* keyName) {
                if (!j.contains(keyName) || !j[keyName].is_array()) return;
                for (auto& x : j[keyName]) {
                    std::vector<MaterialId> inputs;
                    if (x.contains("in") && x["in"].is_object()) {
                        const auto& in = x["in"];
                        if (in.contains("bars"))
                            for (auto& s : in["bars"]) inputs.push_back(idFromStr(s.get<std::string>()));
                        if (in.contains("composites"))
                            for (auto& s : in["composites"]) inputs.push_back(idFromStr(s.get<std::string>()));
                        if (in.contains("hyper")) // for T7 we may have a single hyper input
                            inputs.push_back(idFromStr(in["hyper"].get<std::string>()));
                    }
                    std::string cat = x.contains("catalyst") ? x["catalyst"].get<std::string>() :
                        (std::string)(keyName == std::string("t6_hyperalloy") ? "VOI" :
                            keyName == std::string("t7_divine") ? "VAE+UMB" : "RIF");
                    MaterialId out = idFromStr(x.at("out").get<std::string>());
                    std::string mk = makeMixKey(inputs, cat);
                    tmp.impl_->mix_map[mk] = out;
                }
                };
            ingestMix("t5_superalloy");
            ingestMix("t6_hyperalloy");
            ingestMix("t7_divine");
        }

        // recipe_components_fusion_v1.json
        {
            std::ifstream f(comp_fusion_path);
            if (!f) { std::cerr << "[RiftCraft] open failed: " << comp_fusion_path << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) {
                std::cerr << "[RiftCraft] parse error: " << e.what() << "\n"; return false;
            }
            if (j.contains("recipes") && j["recipes"].is_array()) {
                for (auto& r : j["recipes"]) {
                    // We expect concrete part ids resolved by caller; here we only store the out id keyed by (A,B)
                    if (!r.contains("out")) continue;
                    PartId outId = 0;
                    if (r["out"].is_object() && r["out"].contains("id")) {
                        if (r["out"]["id"].is_string()) outId = (PartId)std::hash<std::string>{}(r["out"]["id"].get<std::string>());
                        else outId = r["out"]["id"].get<uint64_t>();
                    }
                    else if (r["out"].is_string()) {
                        outId = (PartId)std::hash<std::string>{}(r["out"].get<std::string>());
                    }
                    else continue;

                    // For simplicity, allow the bench/server to compute (A,B) key on the fly:
                    // We don’t store inputs here; fuse_part_out expects exact (A,B) already mapped by server-side resolver.
                    // If you want to keep a literal map, add "input_ids":[partA,partB] to JSON and load here.
                    // Here we skip input indexing and rely on server to call fuse_part_out with known key.
                    // (See note below on how to fill fuse_map explicitly.)
                }
            }
            // NOTE: If you want literal mapping A+B->out here, extend JSON with concrete part ids and fill:
            // uint64_t key = (min(A,B)<<32) ^ max(A,B); tmp.impl_->fuse_map[key] = outId;
        }

        swapIn(std::move(tmp));
        return true;
    }

#else

    bool Registry::loadFromJson(const std::string&, const std::string&) {
        std::cerr << "[RiftCraft] loader disabled; build with RIFTCRAFT_ENABLE_JSON\n";
        return false;
    }

#endif

    // ---------- Engine gating & execution ----------

    static bool stationAllowed(const std::string& need, const std::string& st) {
        const auto N = normCat(need), S = normCat(st);
        if (N == "RIFTFORGE") return S == "RIFTFORGE";
        if (N == "FORGE")     return S == "FORGE";
        if (N == "P_FORGE")   return S == "P_FORGE";
        if (N == "GODFORGE")  return S == "GODFORGE";
        return N == S;
    }

    Status Engine::craftT3(IMaterialBank& mb, IParticleBank& pb,
        const std::vector<std::string>& coreParticles,
        int voidPlusUnits, const Gate& g,
        MaterialId& out)
    {
        // Gates: station RIFTFORGE, RL >= 30; consumes |coreParticles| core particles and voidPlusUnits of VOI
        if (!stationAllowed("RIFTFORGE", g.station)) return Status::FORBIDDEN_STATION;
        if (g.RL < 30) return Status::RL_FORBIDDEN;

        auto outOpt = R_->t3_riftforged_out(coreParticles, voidPlusUnits);
        if (!outOpt) return Status::UNKNOWN_RECIPE;

        // Check particles
        std::unordered_map<std::string, int> need;
        for (auto& p : coreParticles) need[normCat(p)]++;
        need["VOI"] += std::max(0, voidPlusUnits);

        for (auto& kv : need) {
            if (pb.count(kv.first) < kv.second) return Status::INSUFFICIENT_INPUT;
        }
        // Consume
        for (auto& kv : need) {
            if (!pb.consume(kv.first, kv.second)) return Status::BANK_ERROR;
        }
        // Grant output material
        if (!mb.grant(*outOpt, 1)) return Status::BANK_ERROR;

        out = *outOpt;
        return Status::OK;
    }

    Status Engine::craftT4(IMaterialBank& mb,
        MaterialId base, MaterialId rfe, const Gate& g,
        MaterialId& out)
    {
        if (!stationAllowed("FORGE", g.station)) return Status::FORBIDDEN_STATION;
        if (g.RL < 40) return Status::RL_FORBIDDEN;

        auto o = R_->t4_bond_out(base, rfe);
        if (!o) return Status::UNKNOWN_RECIPE;

        if (mb.count(base) < 1 || mb.count(rfe) < 1) return Status::INSUFFICIENT_INPUT;
        if (!mb.consume(base, 1)) return Status::BANK_ERROR;
        if (!mb.consume(rfe, 1)) { mb.consume(base, -1); return Status::BANK_ERROR; }
        if (!mb.grant(*o, 1)) { mb.consume(base, -1); mb.consume(rfe, -1); return Status::BANK_ERROR; }

        out = *o;
        return Status::OK;
    }

    Status Engine::craftMix(IMaterialBank& mb,
        const std::vector<MaterialId>& inBars,
        const std::string& catalyst, const Gate& g,
        MaterialId& out)
    {
        // Map catalyst to station/RL gates
        const auto CAT = normCat(catalyst);
        if (CAT == "RIF") { if (!stationAllowed("RIFTFORGE", g.station)) return Status::FORBIDDEN_STATION; if (g.RL < 60) return Status::RL_FORBIDDEN; }
        else if (CAT == "UMB") { if (!stationAllowed("RIFTFORGE", g.station)) return Status::FORBIDDEN_STATION; if (g.RL < 60) return Status::RL_FORBIDDEN; }
        else if (CAT == "VOI") { if (!stationAllowed("P_FORGE", g.station)) return Status::FORBIDDEN_STATION; if (g.RL < 80) return Status::RL_FORBIDDEN; }
        else if (CAT == "VAE" || CAT == "VAE+UMB") { if (!stationAllowed("GODFORGE", g.station)) return Status::FORBIDDEN_STATION; if (g.RL < 100) return Status::RL_FORBIDDEN; }
        else { /* unknown catalyst allowed to be matched by registry if present */ }

        auto o = R_->mix_out(inBars, catalyst);
        if (!o) return Status::UNKNOWN_RECIPE;

        // Check & consume inputs (1 each)
        for (auto m : inBars) {
            if (mb.count(m) < 1) return Status::INSUFFICIENT_INPUT;
        }
        // All-or-nothing consume
        size_t consumed = 0;
        for (auto m : inBars) {
            if (!mb.consume(m, 1)) { // rollback
                for (size_t i = 0; i < consumed; i++) mb.consume(inBars[i], -1);
                return Status::BANK_ERROR;
            }
            consumed++;
        }
        if (!mb.grant(*o, 1)) {
            for (auto m : inBars) mb.consume(m, -1);
            return Status::BANK_ERROR;
        }
        out = *o;
        return Status::OK;
    }

    Status Engine::fusePart(PartId a, PartId b, const Gate& g, PartId& out) {
        // No station requirement by default; if you want to enforce RIFTFORGE/RL>=30 for fusions, do it here.
        (void)g;
        auto o = R_->fuse_part_out(a, b);
        if (!o) return Status::UNKNOWN_RECIPE;
        out = *o;
        return Status::OK;
    }

} // namespace RiftCraft
