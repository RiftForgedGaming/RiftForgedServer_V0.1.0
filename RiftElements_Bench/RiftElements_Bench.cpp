// RiftElements_Bench.cpp
// Usage:
//   RiftElements_Bench
//     [--elements .\data\elements\elements_v1.json]
//     [--bars .\data\bars_v1.json]
//     [--iters 500000]
//     [--threads 8]
//     [--nopersist]      // preview only (no consumption)
// Notes:
//   • Requires RiftElements.lib with loader built if you want JSON loading:
//       define RIFTELEMENTS_ENABLE_JSON for the lib target and link nlohmann_json.
//   • Otherwise, falls back to a minimal in-code seed (Iron→Ore→Bar).

#include <chrono>
#include <iostream>
#include <iomanip>
#include <thread>
#include <vector>
#include <atomic>
#include <random>
#include <mutex>
#include <unordered_map>
#include <string>
#include <cstring>

#include "include/RiftElements/RiftElements.hpp"

using namespace RiftElements;

// ---------- helpers ----------
static inline uint64_t fnv1a64(uint64_t h, uint64_t v) { h ^= v; h *= 1099511628211ull; return h; }
static inline uint32_t IdFromStr(const std::string& s) { return static_cast<uint32_t>(std::hash<std::string>{}(s)); }

static const char* to_string(Status s) {
    switch (s) {
    case Status::OK:                return "OK";
    case Status::UNKNOWN_RECIPE:    return "UNKNOWN_RECIPE";
    case Status::WRONG_CATALYST:    return "WRONG_CATALYST";
    case Status::BAD_INPUTS:        return "BAD_INPUTS";
    case Status::INSUFFICIENT_INPUT:return "INSUFFICIENT_INPUT";
    case Status::STATION_FORBIDDEN: return "STATION_FORBIDDEN";
    case Status::RL_FORBIDDEN:      return "RL_FORBIDDEN";
    case Status::BANK_ERROR:        return "BANK_ERROR";
    default:                        return "?";
    }
}

// ---------- simple material bank for the bench ----------
struct BenchBank : IMaterialBank {
    int countElement(ElementId e) const override {
        std::lock_guard<std::mutex> lk(mx);
        auto it = elements.find(e); return (it == elements.end() ? 0 : it->second);
    }
    bool consumeElement(ElementId e, int q) override {
        std::lock_guard<std::mutex> lk(mx);
        int& c = elements[e];
        if (q >= 0) { if (c < q) return false; c -= q; return true; }
        c -= q; return true; // refund
    }
    int countMaterial(MaterialId m) const override {
        std::lock_guard<std::mutex> lk(mx);
        auto it = mats.find(m); return (it == mats.end() ? 0 : it->second);
    }
    bool consumeMaterial(MaterialId m, int q) override {
        std::lock_guard<std::mutex> lk(mx);
        int& c = mats[m];
        if (q >= 0) { if (c < q) return false; c -= q; return true; }
        c -= q; return true; // refund
    }
    bool grantMaterial(MaterialId m, int q) override {
        std::lock_guard<std::mutex> lk(mx);
        mats[m] += q; return true;
    }

    void addElem(const std::string& id, int q) { elements[IdFromStr(id)] += q; }
    void addMat(const std::string& id, int q) { mats[IdFromStr(id)] += q; }
    // ctor/dtor
    BenchBank() = default;
    ~BenchBank() = default;

    // Copy ctor: copy maps under other's lock; mutex is freshly constructed.
    BenchBank(const BenchBank& other) {
        std::lock_guard<std::mutex> lk(other.mx);
        elements = other.elements;
        mats = other.mats;
    }

    // Copy assignment: lock both; copy maps; leave mutex as-is.
    BenchBank& operator=(const BenchBank& other) {
        if (this != &other) {
            // C++17: std::scoped_lock can lock multiple mutexes safely
            std::scoped_lock<std::mutex, std::mutex> lock(mx, other.mx);
            elements = other.elements;
            mats = other.mats;
        }
        return *this;
    }

    // Move is fine with defaulted behavior
    BenchBank(BenchBank&&) noexcept = default;
    BenchBank& operator=(BenchBank&&) noexcept = default;

    // storage
    std::unordered_map<ElementId, int>  elements;
    std::unordered_map<MaterialId, int> mats;
    mutable std::mutex mx;
};

// ---------- minimal seed (if JSON unavailable) ----------
// Uses the conventions from your bars_v1.json examples.
static void SeedMinimal(Registry& reg) {
    reg.clear();
    // Elements as MaterialDefs (tier=1)
    MaterialDef eIron{ IdFromStr("ELM_IRON"), "ELM_IRON", MaterialKind::Element, 1, {"Weapon","Armor","Structural"} };
    reg.addMaterialDef(eIron);

    // T2.FUSION: Iron + Iron + SOL -> ORE_IRON_T2
    reg.addMaterialDef({ IdFromStr("ORE_IRON_T2"), "ORE_IRON_T2", MaterialKind::Ore, 2, {} });
    reg.addMatterRecipe({ eIron.id, Catalyst::SOL, IdFromStr("ORE_IRON_T2") });

    // T2.REFINE: ORE_IRON_T2 + ORE_IRON_T2 + SOL -> BAR_IRON_T2
    reg.addMaterialDef({ IdFromStr("BAR_IRON_T2"), "BAR_IRON_T2", MaterialKind::Bar, 2, {} });
    reg.addRefineRecipe({ IdFromStr("ORE_IRON_T2"), IdFromStr("ORE_IRON_T2"), Catalyst::SOL, IdFromStr("BAR_IRON_T2") });
}

// ---------- CLI ----------
struct Args {
    std::string elementsPath;
    std::string barsPath;
    int iters = 200000000;
    int threads = 2;
    bool noPersist = false;
};

static Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--elements") && i + 1 < argc) a.elementsPath = argv[++i];
        else if (!std::strcmp(argv[i], "--bars") && i + 1 < argc) a.barsPath = argv[++i];
        else if (!std::strcmp(argv[i], "--iters") && i + 1 < argc) a.iters = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) a.threads = std::max(0, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--nopersist")) a.noPersist = true;
        else if (!std::strcmp(argv[i], "--help")) {
            std::cout << "RiftElements_Bench [--elements .\\data\\elements\\elements_v1.json] "
                "[--bars .\\data\\bars_v1.json] [--iters N] [--threads T] [--nopersist]\n";
            std::exit(0);
        }
    }
    if (a.elementsPath.empty()) a.elementsPath = ".\\data\\elements\\elements_v1.json";
    if (a.barsPath.empty())     a.barsPath = ".\\data\\bars\\bars_v1.json";
    return a;
}

int main(int argc, char** argv) {
    std::cout << "[bench] RiftElements T2 gating (Elements -> Matter -> Stock)\n";
    Args args = parseArgs(argc, argv);

    // Load registry
    Registry reg;
#if defined(RIFTELEMENTS_ENABLE_JSON)
    bool loaded = LoadT2FromJson(reg, args.elementsPath, args.barsPath);
    std::cout << "[bench] JSON load " << (loaded ? "OK" : "FAILED")
        << " (elements=" << args.elementsPath << ", bars=" << args.barsPath << ")\n";
    if (!loaded) { std::cout << "[bench] Seeding minimal in-code recipes.\n"; SeedMinimal(reg); }
#else
    std::cout << "[bench] Loader disabled; seeding minimal in-code recipes.\n";
    SeedMinimal(reg);
#endif

    Engine eng(&reg);

    // Build a generous bank
    BenchBank bank;
    // Give a lot of Iron elements & Ore for refine path
    bank.addElem("ELM_IRON", 1'000'000);
    bank.addMat("ORE_IRON_T2", 1'000'000);

    // Known ids for sanity (via same hash)
    const ElementId E_IRON = IdFromStr("ELM_IRON");
    const MaterialId ORE_IRON = IdFromStr("ORE_IRON_T2");
    const MaterialId BAR_IRON = IdFromStr("BAR_IRON_T2");

    // Sanity: preview & execute T2.FUSION (Iron -> Ore)
    {
        GateContext g{ "SMELT", 15 };
        auto [st, outPrev] = eng.previewMatter(E_IRON, Catalyst::SOL, g);
        std::cout << "[sanity] preview T2.FUSION Iron+Iron+SOL -> "
            << (st == Status::OK ? "OK" : to_string(st))
            << (outPrev ? " out=" + std::to_string(*outPrev) : "") << "\n";
    }
    {
        BenchBank tiny;
        tiny.addElem("ELM_IRON", 1); // need 2
        GateContext g{ "SMELT", 15 };
        MaterialId out{};
        auto st = eng.fuseElementToMatter(tiny, E_IRON, Catalyst::SOL, g, /*costPerUnitElem=*/1, out);
        std::cout << "[sanity] execute T2.FUSION with insufficient elems -> " << to_string(st) << "\n";
    }
    {
        GateContext g{ "SMELT", 15 };
        MaterialId out{};
        auto st = eng.fuseElementToMatter(bank, E_IRON, Catalyst::SOL, g, 1, out);
        std::cout << "[sanity] execute T2.FUSION Iron -> " << to_string(st)
            << (st == Status::OK ? " out=" + std::to_string(out) : "") << "\n";
    }

    // Sanity: preview & execute T2.REFINE (Ore -> Bar)
    {
        GateContext g{ "FORGE", 25 };
        auto [st, outPrev] = eng.previewRefine(ORE_IRON, ORE_IRON, Catalyst::SOL, g);
        std::cout << "[sanity] preview T2.REFINE Ore+Ore+SOL -> "
            << (st == Status::OK ? "OK" : to_string(st))
            << (outPrev ? " out=" + std::to_string(*outPrev) : "") << "\n";
    }
    {
        BenchBank tiny;
        tiny.addMat("ORE_IRON_T2", 1); // need 2
        GateContext g{ "FORGE", 25 };
        MaterialId out{};
        auto st = eng.refineToStock(tiny, ORE_IRON, ORE_IRON, Catalyst::SOL, g, /*costPerUnitEach=*/1, out);
        std::cout << "[sanity] execute T2.REFINE with insufficient ore -> " << to_string(st) << "\n";
    }
    {
        GateContext g{ "FORGE", 25 };
        MaterialId out{};
        auto st = eng.refineToStock(bank, ORE_IRON, ORE_IRON, Catalyst::SOL, g, 1, out);
        std::cout << "[sanity] execute T2.REFINE Ore -> " << to_string(st)
            << (st == Status::OK ? " out=" + std::to_string(out) : "") << "\n";
    }

    // -------- throughput: mixed preview/execute ----------
    const int N = args.iters;
    uint64_t crc = 1469598103934665603ull;

    auto t0 = std::chrono::high_resolution_clock::now();
    if (args.noPersist) {
        // Preview-only: alternate matter and refine previews
        GateContext gFus{ "SMELT", 20 };
        GateContext gRef{ "FORGE", 30 };
        for (int i = 0; i < N; i++) {
            if ((i & 1) == 0) {
                auto [st, out] = eng.previewMatter(E_IRON, Catalyst::SOL, gFus);
                crc = fnv1a64(crc, (st == Status::OK && out ? *out : uint64_t(st)));
            }
            else {
                auto [st, out] = eng.previewRefine(ORE_IRON, ORE_IRON, Catalyst::SOL, gRef);
                crc = fnv1a64(crc, (st == Status::OK && out ? *out : uint64_t(st)));
            }
        }
    }
    else {
        // Execute: give the bench its own bank so we don't fight over counts
        BenchBank execBank = bank;
        GateContext gFus{ "SMELT", 20 };
        GateContext gRef{ "FORGE", 30 };
        for (int i = 0; i < N; i++) {
            if ((i & 1) == 0) {
                MaterialId out{};
                auto st = eng.fuseElementToMatter(execBank, E_IRON, Catalyst::SOL, gFus, 1, out);
                crc = fnv1a64(crc, (st == Status::OK ? out : uint64_t(st)));
            }
            else {
                MaterialId out{};
                auto st = eng.refineToStock(execBank, ORE_IRON, ORE_IRON, Catalyst::SOL, gRef, 1, out);
                crc = fnv1a64(crc, (st == Status::OK ? out : uint64_t(st)));
            }
        }
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double nsPer = (ms * 1e6) / double(N);
    std::cout << std::fixed << std::setprecision(3)
        << "[single] iters=" << N << " time=" << ms << " ms  ~" << nsPer << " ns/op"
        << "  crc=0x" << std::hex << crc << std::dec << "\n";

    // -------- multi-thread ----------
    if (args.threads > 1) {
        int T = args.threads;
        int per = N / T;
        std::atomic<uint64_t> crcAll{ 1469598103934665603ull };

        auto worker = [&](int tid) {
            uint64_t c = 1469598103934665603ull;
            if (args.noPersist) {
                GateContext gFus{ "SMELT", 20 };
                GateContext gRef{ "FORGE", 30 };
                for (int i = 0; i < per; i++) {
                    if ((i & 1) == 0) {
                        auto [st, out] = eng.previewMatter(E_IRON, Catalyst::SOL, gFus);
                        c = fnv1a64(c, (st == Status::OK && out ? *out : uint64_t(st)));
                    }
                    else {
                        auto [st, out] = eng.previewRefine(ORE_IRON, ORE_IRON, Catalyst::SOL, gRef);
                        c = fnv1a64(c, (st == Status::OK && out ? *out : uint64_t(st)));
                    }
                }
            }
            else {
                // per-thread bank: no contention
                BenchBank local = bank;
                GateContext gFus{ "SMELT", 20 };
                GateContext gRef{ "FORGE", 30 };
                for (int i = 0; i < per; i++) {
                    if ((i & 1) == 0) {
                        MaterialId out{}; auto st = eng.fuseElementToMatter(local, E_IRON, Catalyst::SOL, gFus, 1, out);
                        c = fnv1a64(c, (st == Status::OK ? out : uint64_t(st)));
                    }
                    else {
                        MaterialId out{}; auto st = eng.refineToStock(local, ORE_IRON, ORE_IRON, Catalyst::SOL, gRef, 1, out);
                        c = fnv1a64(c, (st == Status::OK ? out : uint64_t(st)));
                    }
                }
            }
            // fold
            uint64_t prev = crcAll.load();
            uint64_t want;
            do { want = fnv1a64(prev, c); } while (!crcAll.compare_exchange_weak(prev, want));
            };

        auto m0 = std::chrono::high_resolution_clock::now();
        std::vector<std::thread> threads; threads.reserve(T);
        for (int t = 0; t < T; t++) threads.emplace_back(worker, t);
        for (auto& th : threads) th.join();
        auto m1 = std::chrono::high_resolution_clock::now();
        double mms = std::chrono::duration<double, std::milli>(m1 - m0).count();
        double m_nsPer = (mms * 1e6) / double(per * T);
        std::cout << "[multi ] threads=" << T << " iters=" << (per * T) << " time=" << mms
            << " ms  ~" << m_nsPer << " ns/op  crc=0x" << std::hex << crcAll.load() << std::dec << "\n";
    }

    std::cout << "[reg] versionHash=0x" << std::hex << reg.versionHash() << std::dec << "\n";
    std::cout << "[done]\n";
    return 0;
}
