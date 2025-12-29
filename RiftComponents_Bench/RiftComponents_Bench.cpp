// RiftComponents_Bench.cpp
// Bench for 3-part assembly with compatibility-aware picking.
// Requires: equipment_triplets_v1.json, parts_catalog_v1.json next to the exe (or tweak paths).

#include "include/RiftComponents/RiftComponents.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <vector>
#include <random>
#include <chrono>
#include <iomanip>
#include <unordered_map>
#include <algorithm>

using nlohmann::json;
using namespace RiftComponents;

struct CatMem : IPartsCatalog {
    std::unordered_map<PartId, PartInfo> map;
    std::optional<PartInfo> get(PartId id) const override {
        auto it = map.find(id); if (it == map.end()) return std::nullopt; return it->second;
    }
};
struct TripMem : ITriplets {
    std::unordered_map<std::string, TripletSpec> map;
    std::optional<TripletSpec> get(const std::string& k) const override {
        auto it = map.find(k); if (it == map.end()) return std::nullopt; return it->second;
    }
};

static PartId pidFrom(const std::string& s){ return (PartId)std::hash<std::string>{}(s); }
static bool eqi(const std::string& a, const std::string& b){
    if (a.size()!=b.size()) return false;
    for (size_t i=0;i<a.size();++i) if ((char)std::tolower((unsigned char)a[i])!=(char)std::tolower((unsigned char)b[i])) return false;
    return true;
}

int main(int argc, char** argv) {
    std::string tripPath  = ".\\data\\components\\equipment_triplets_v1.json";
    std::string partsPath = ".\\data\\components\\parts_catalog_v1.json";
    int iters = 20000000; if (argc > 1) iters = std::max(1, std::atoi(argv[1]));

    // ---- load triplets
    TripMem trip;
    {
        std::ifstream f(tripPath); if (!f) { std::cerr << "open " << tripPath << " failed\n"; return 1; }
        json j; f >> j;
        if (!j.contains("classes") || !j["classes"].is_array()) { std::cerr<<"no classes[]\n"; return 1; }
        for (auto& c : j["classes"]) {
            TripletSpec t{};
            t.klass = c.at("class").get<std::string>();
            auto ps = c.at("parts");
            t.parts[0] = TripletSlot{ ps[0]["slot"].get<std::string>(), ps[0]["family"].get<std::string>() };
            t.parts[1] = TripletSlot{ ps[1]["slot"].get<std::string>(), ps[1]["family"].get<std::string>() };
            t.parts[2] = TripletSlot{ ps[2]["slot"].get<std::string>(), ps[2]["family"].get<std::string>() };
            if (c.contains("tier_weighting")) {
                t.wCore     = c["tier_weighting"].value("CORE",     0.5);
                t.wHandling = c["tier_weighting"].value("HANDLING", 0.3);
                t.wMod      = c["tier_weighting"].value("MODIFIER", 0.2);
            }
            trip.map[t.klass] = t;
        }
    }

    // ---- load parts
    CatMem cat;
    {
        std::ifstream f(partsPath); if (!f) { std::cerr << "open " << partsPath << " failed\n"; return 1; }
        json j; f >> j;
        if (!j.contains("parts") || !j["parts"].is_array()) { std::cerr<<"no parts[]\n"; return 1; }
        for (auto& p : j["parts"]) {
            PartInfo info{};
            std::string sid = p.at("id").get<std::string>();
            info.id          = pidFrom(sid);
            info.family      = p.at("family").get<std::string>();
            info.name        = p.value("name", sid);
            info.form_factor = p.value("form_factor", "");
            info.handed      = p.value("handed", "");
            info.tier        = (uint8_t)p.value("tier", 0);
            info.req_level   = p.value("req_level", 1);
            if (p.contains("type_tags"))     for (auto& t : p["type_tags"])     info.type_tags.push_back(t.get<std::string>());
            if (p.contains("resonance_tags"))for (auto& t : p["resonance_tags"])info.resonance_tags.push_back(t.get<std::string>());
            cat.map.emplace(info.id, std::move(info));
        }
    }

    Engine eng(&trip, &cat);

    // ---- choose class
    const std::string klass = "BladeWeapon";
    auto tSpecOpt = trip.get(klass);
    if (!tSpecOpt) { std::cerr << klass << " not in triplets\n"; return 1; }
    const auto& tSpec = *tSpecOpt;

    // index parts by family for quick scans
    std::unordered_map<std::string, std::vector<PartId>> byFamily;
    for (auto& kv : cat.map) byFamily[kv.second.family].push_back(kv.first);

    std::mt19937_64 rng(12345);
    auto pickFrom = [&](const std::vector<PartId>& v)->PartId {
        return v[ std::uniform_int_distribution<size_t>(0, v.size()-1)(rng) ];
    };

    auto compatiblePool = [&](const std::string& family,
                              const std::string& needFF,
                              const std::string& needHand)->std::vector<PartId>
    {
        std::vector<PartId> out;
        auto it = byFamily.find(family);
        if (it == byFamily.end()) return out;
        for (auto pid : it->second) {
            const auto& pi = cat.map.at(pid);
            bool ffOK   = pi.form_factor.empty() || needFF.empty() || eqi(pi.form_factor, needFF);
            bool handOK = pi.handed.empty()      || needHand.empty()|| eqi(pi.handed, needHand);
            if (ffOK && handOK) out.push_back(pid);
        }
        if (out.empty()) {
            // fallback to any in family if no exact match
            out = it->second;
        }
        return out;
    };

    // ---------- sanity with compatibility ----------
    PartId corePick;
    {
        // choose any core, then conform other parts to its form_factor/handedness
        const auto& coreFam = tSpec.parts[0].family;
        const auto& handFam = tSpec.parts[1].family;
        const auto& modFam  = tSpec.parts[2].family;

        if (byFamily[coreFam].empty() || byFamily[handFam].empty() || byFamily[modFam].empty()) {
            std::cerr << "not enough parts per family\n"; return 1;
        }

        corePick = pickFrom(byFamily[coreFam]);
        const auto& coreInfo = cat.map.at(corePick);
        auto handPool = compatiblePool(handFam, coreInfo.form_factor, coreInfo.handed);
        auto modPool  = compatiblePool(modFam,  coreInfo.form_factor, coreInfo.handed);

        AssembleSpec s{ klass, corePick, pickFrom(handPool), pickFrom(modPool) };
        auto prev = eng.previewTier(s);
        std::cout << "[sanity] preview tier: "
                  << (int)(prev.second.value_or(255)) << " status=" << (int)prev.first << "\n";
        auto asmRes = eng.assemble(s, /*playerLevel*/ 120);
        std::cout << "[sanity] assemble status=" << (int)asmRes.first
                  << (asmRes.second ? " ok" : " fail") << "\n";
        if (!asmRes.second) { std::cerr << "assembly failed; check catalog form_factor/hand\n"; return 2; }
    }

    // ---------- benchmark assemble with compatibility ----------
    auto t0 = std::chrono::high_resolution_clock::now();
    uint64_t crc = 1469598103934665603ull;
    for (int i = 0; i < iters; i++) {
        // pick a (random) core and derive constraints
        const auto& coreFam = tSpec.parts[0].family;
        const auto& handFam = tSpec.parts[1].family;
        const auto& modFam  = tSpec.parts[2].family;

        PartId c = pickFrom(byFamily[coreFam]);
        const auto& ci = cat.map.at(c);
        auto handPool = compatiblePool(handFam, ci.form_factor, ci.handed);
        auto modPool  = compatiblePool(modFam,  ci.form_factor, ci.handed);

        AssembleSpec s{ klass, c, pickFrom(handPool), pickFrom(modPool) };
        auto r = eng.assemble(s, 120);
        uint64_t v = (r.second ? r.second->iid : (uint64_t)r.first);
        crc ^= v; crc *= 1099511628211ull;
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::cout << "[bench] assemble x" << iters << " -> "
              << std::fixed << std::setprecision(3)
              << ms << " ms  ~" << (ms * 1e6 / iters) << " ns/op  crc=0x"
              << std::hex << crc << std::dec << "\n";

    // ---------- swap benchmark (respecting compatibility) ----------
    // build a valid base first
    const auto& coreInfo = cat.map.at(corePick);
    auto handPool0 = compatiblePool(tSpec.parts[1].family, coreInfo.form_factor, coreInfo.handed);
    auto modPool0  = compatiblePool(tSpec.parts[2].family,  coreInfo.form_factor, coreInfo.handed);

    AssembleSpec base{ klass, corePick, handPool0.front(), modPool0.front() };
    auto baseAsm = eng.assemble(base, 120).second.value();

    auto t2 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iters; i++) {
        bool swapHandling = (i & 1);
        if (swapHandling) {
            PartId newH = pickFrom(handPool0);
            auto sw = eng.swapPart(baseAsm, "HANDLING", newH, 120);
            uint64_t v = (sw.second ? sw.second->iid : (uint64_t)sw.first);
            crc ^= v; crc *= 1099511628211ull;
        } else {
            PartId newM = pickFrom(modPool0);
            auto sw = eng.swapPart(baseAsm, "MOD", newM, 120);
            uint64_t v = (sw.second ? sw.second->iid : (uint64_t)sw.first);
            crc ^= v; crc *= 1099511628211ull;
        }
    }
    auto t3 = std::chrono::high_resolution_clock::now();
    ms = std::chrono::duration<double, std::milli>(t3 - t2).count();
    std::cout << "[bench] swap x" << iters << " -> "
              << std::fixed << std::setprecision(3)
              << ms << " ms  ~" << (ms * 1e6 / iters) << " ns/op  crc=0x"
              << std::hex << crc << std::dec << "\n";

    return 0;
}
