// RiftCraft_Bench.cpp
// Build RiftCraft.lib with -DRIFTCRAFT_ENABLE_JSON and nlohmann/json available.

#include "include/RiftCrafting/RiftCrafting.hpp"
#include <iostream>
#include <vector>
#include <unordered_map>
#include <chrono>
#include <iomanip>
#include <random>
#include <nlohmann/json.hpp>
using namespace RiftCraft;

struct MB : IMaterialBank {
    std::unordered_map<MaterialId, int> m;
    int  count(MaterialId id) const override { auto it = m.find(id); return it == m.end() ? 0 : it->second; }
    bool consume(MaterialId id, int q) override { int& c = m[id]; if (q >= 0) { if (c < q) return false; c -= q; } else c -= q; return true; }
    bool grant(MaterialId id, int q) override { m[id] += q; return true; }
};
struct PB : IParticleBank {
    std::unordered_map<std::string, int> p;
    int  count(const std::string& s) const override { auto it = p.find(s); return it == p.end() ? 0 : it->second; }
    bool consume(const std::string& s, int q) override { int& c = p[s]; if (q >= 0) { if (c < q) return false; c -= q; } else c -= q; return true; }
};

static MaterialId mid(const char* s) { return (MaterialId)std::hash<std::string>{}(std::string(s)); }

int main(int /*argc*/, char** /*argv*/) {
    std::string bars = ".\\data\\bars\\bars_v1.json";
    std::string fusion = ".\\data\\recipes\\recipe_components_fusion_v1.json";

    Registry reg;
#if defined(RIFTCRAFT_ENABLE_JSON)
    bool ok = reg.loadFromJson(bars, fusion);
    std::cout << "[bench] Registry load " << (ok ? "OK" : "FAIL") << "\n";
    if (!ok) return 1;
#else
    std::cout << "[bench] loader disabled\n"; return 1;
#endif
    Engine eng(&reg);

    MB mb; PB pb;
    // seed particles: many cores and some VOI
    pb.p["SOL"] = 1'000'000; pb.p["VER"] = 1'000'000; pb.p["GLA"] = 1'000'000; pb.p["RIF"] = 1'000'000; pb.p["VOI"] = 1'000'000;

    // sample known recipe from bars_v1.json:
    // t3: (SOL,SOL,GLA,GLA,RIF)+VOI -> RFE_HELIONITE
    std::vector<std::string> core = { "SOL","SOL","GLA","GLA","RIF" };
    MaterialId out{};
    auto st = eng.craftT3(mb, pb, core, /*void+*/1, Gate{ "RIFTFORGE", 50 }, out);
    std::cout << "[sanity] T3 craft -> " << (int)st << " out=" << out << "\n";

    // seed base ore for T4 (from bars_v1 example: ORE_IRON_T2 + RFE_HELIONITE -> BAR_HELIONITE_STEEL_T4)
    mb.m[mid("ORE_IRON_T2")] = 10000;
    st = eng.craftT4(mb, mid("ORE_IRON_T2"), out, Gate{ "FORGE", 60 }, out);
    std::cout << "[sanity] T4 bond -> " << (int)st << " out=" << out << "\n";

    // benchmark T3 crafts
    int iters = 20000000;
    uint64_t crc = 1469598103934665603ULL;
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iters; i++) {
        MaterialId o{};
        auto s = eng.craftT3(mb, pb, core, 1, Gate{ "RIFTFORGE", 60 }, o);
        crc ^= (s == Status::OK ? o : (uint64_t)s); crc *= 1099511628211ull;
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::cout << "[bench] T3 x" << iters << " -> " << std::fixed << std::setprecision(3)
        << ms << " ms ~ " << (ms * 1e6 / iters) << " ns/op  crc=0x" << std::hex << crc << std::dec << "\n";

    // benchmark T4 bonds
    std::vector<MaterialId> rfes = { mid("RFE_HELIONITE"), mid("RFE_PHASITE"), mid("RFE_GLACIUM") };
    auto pickRfe = [&]() { return rfes[std::uniform_int_distribution<int>(0, (int)rfes.size() - 1)(*(new std::mt19937(1337)))]; };

    // seed many base ores
    mb.m[mid("ORE_IRON_T2")] += 1'000'000;
    auto t2 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iters; i++) {
        MaterialId o{};
        auto s = eng.craftT4(mb, mid("ORE_IRON_T2"), rfes[i % rfes.size()], Gate{ "FORGE", 70 }, o);
        crc ^= (s == Status::OK ? o : (uint64_t)s); crc *= 1099511628211ull;
    }
    auto t3 = std::chrono::high_resolution_clock::now();
    ms = std::chrono::duration<double, std::milli>(t3 - t2).count();
    std::cout << "[bench] T4 x" << iters << " -> " << std::fixed << std::setprecision(3)
        << ms << " ms ~ " << (ms * 1e6 / iters) << " ns/op  crc=0x" << std::hex << crc << std::dec << "\n";

    std::cout << "[done]\n";
    return 0;
}
