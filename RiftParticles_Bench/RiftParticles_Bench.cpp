// RiftParticles_Bench.cpp
// Build this in your RiftParticles_Bench project.
// Usage:
//   RiftParticles_Bench [--json .\data\elements_v1.json] [--iters 200000] [--threads 4] [--nopersist]
// If --json is omitted (or loader disabled), it seeds a minimal triad map in code.
#define RIFTPARTICLES_ENABLE_JSON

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
#include <optional>
#include "include/RiftParticles/RiftParticles.hpp"
#include "nlohmann/json.hpp"
using namespace RiftParticles;

// ---------- pretty helpers ----------
static const char* to_string(Particle p) {
    switch (p) {
    case Particle::SOL: return "SOL";
    case Particle::VER: return "VER";
    case Particle::GLA: return "GLA";
    case Particle::RIF: return "RIF";
    case Particle::VOI: return "VOI";
    case Particle::VAE: return "VAE";
    case Particle::UMB: return "UMB";
    default:            return "?";
    }
}
static const char* to_string(SynthesizeStatus s) {
    switch (s) {
    case SynthesizeStatus::OK:                   return "OK";
    case SynthesizeStatus::INVALID_PARTICLE:     return "INVALID_PARTICLE";
    case SynthesizeStatus::UNKNOWN_TRIAD:        return "UNKNOWN_TRIAD";
    case SynthesizeStatus::INSUFFICIENT_PARTICLES:return "INSUFFICIENT_PARTICLES";
    case SynthesizeStatus::BANK_ERROR:           return "BANK_ERROR";
    default:                                     return "?";
    }
}

// tiny FNV-1a for deterministic sanity
static uint64_t fnv1a64(uint64_t h, uint64_t v) {
    h ^= v; h *= 1099511628211ull; return h;
}

// ---------- simple particle bank for the bench ----------
struct BenchBank final : IParticleBank {
    // Allow positive to consume, negative to refund (for potential rollback).
    bool allow_negative_refund{ true };

    int count(Particle p) const override {
        std::lock_guard<std::mutex> lk(m_);
        auto it = m.find((uint8_t)p);
        return (it == m.end()) ? 0 : it->second;
    }
    bool consume(Particle p, int qty) override {
        std::lock_guard<std::mutex> lk(m_);
        int& c = m[(uint8_t)p];
        if (qty >= 0) {
            if (c < qty) return false;
            c -= qty; return true;
        }
        else {
            if (!allow_negative_refund) return false;
            c -= qty; return true;
        }
    }
    void add(Particle p, int qty) {
        std::lock_guard<std::mutex> lk(m_);
        m[(uint8_t)p] += qty;
    }
    void clear() {
        std::lock_guard<std::mutex> lk(m_);
        m.clear();
    }
private:
    mutable std::mutex m_;
    std::unordered_map<uint8_t, int> m;
};

// ---------- minimal seed if JSON not used ----------
static void SeedMinimal(Registry& reg) {
    reg.clear();
    // Map a handful of canonical triads -> element IDs (hash of code strings for stability)
    auto eid = [](const char* s)->ElementId { return (ElementId)std::hash<std::string>{}(s); };

    reg.addElementDef({ eid("ELM_IRON"),      "Iron",      {"Weapon","Armor","Structural"} });
    reg.addElementDef({ eid("ELM_BIOMASS"),   "Biomass",   {"Consumable","Structural"} });
    reg.addElementDef({ eid("ELM_WATER"),     "Water",     {"Consumable","Structural"} });
    reg.addElementDef({ eid("ELM_COPPER"),    "Copper",    {"Accessory","Resonant"} });
    reg.addElementDef({ eid("ELM_SILICON"),   "Silicon",   {"Accessory","Resonant"} });

    reg.addTriadMapping(Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA), eid("ELM_IRON"));
    reg.addTriadMapping(Triad::Canonical(Particle::VER, Particle::VER, Particle::VER), eid("ELM_BIOMASS"));
    reg.addTriadMapping(Triad::Canonical(Particle::GLA, Particle::GLA, Particle::GLA), eid("ELM_WATER"));
    reg.addTriadMapping(Triad::Canonical(Particle::RIF, Particle::RIF, Particle::VER), eid("ELM_COPPER"));
    reg.addTriadMapping(Triad::Canonical(Particle::GLA, Particle::GLA, Particle::VER), eid("ELM_SILICON"));
}

// ---------- CLI ----------
struct Args {
    std::string jsonPath;
    int iters = 200000000;
    int threads = 6;          // 0/1 = single-thread
    bool noPersist = false;   // if true, do not consume (dry-run)
};
static Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--json") && i + 1 < argc) a.jsonPath = argv[++i];
        else if (!std::strcmp(argv[i], "--iters") && i + 1 < argc) a.iters = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) a.threads = std::max(0, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--nopersist")) a.noPersist = true;
        else if (!std::strcmp(argv[i], "--help")) {
            std::cout << "RiftParticles_Bench [--json elements_v1.json] [--iters N] [--threads T] [--nopersist]\n";
            std::exit(0);
        }
    }
    return a;
}

int main(int argc, char** argv) {
    Args args = parseArgs(argc, argv);
    std::cout << "[bench] RiftParticles Particles→Element synthesis\n";

    // Build registry
    Registry reg;
#if defined(RIFTPARTICLES_ENABLE_JSON)
    bool loaded = false;
    if (!args.jsonPath.empty()) {
        loaded = LoadParticlesTriadsFromJsonFiles(reg, args.jsonPath);
        std::cout << "[bench] JSON load " << (loaded ? "OK" : "FAILED") << " from " << args.jsonPath << "\n";
    }
    if (!loaded) {
        std::cout << "[bench] Seeding minimal in-code triads.\n";
        SeedMinimal(reg);
    }
#else
    if (!args.jsonPath.empty()) {
        std::cout << "[bench] Note: JSON loader disabled; rebuild with RIFTPARTICLES_ENABLE_JSON to use --json\n";
    }
    SeedMinimal(reg);
#endif

    Engine eng(&reg);
    BenchBank bank;
    // give a big pile of core particles for the bench
    bank.add(Particle::SOL, 1'000'000);
    bank.add(Particle::VER, 1'000'000);
    bank.add(Particle::GLA, 1'000'000);
    bank.add(Particle::RIF, 1'000'000);

    // --- sanity tests ---
    {
        std::cout << "[sanity] preview Iron (SOL+SOL+GLA)... ";
        auto pr = eng.preview(Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA));
        std::cout << to_string(pr.status)
            << (pr.element ? " id=" + std::to_string(*pr.element) : "") << "\n";
    }
    {
        std::cout << "[sanity] invalid triad (includes VOI)... ";
        auto pr = eng.preview(Triad::Canonical(Particle::SOL, Particle::VOI, Particle::GLA));
        std::cout << to_string(pr.status) << "\n";
    }
    {
        std::cout << "[sanity] insufficient particles test... ";
        BenchBank tiny;
        tiny.add(Particle::SOL, 1); tiny.add(Particle::GLA, 1); // need 2 SOL + 1 GLA for iron if costPerUnit=1? (2 SOL because triad is SOL+SOL+GLA)
        ElementId out{};
        auto st = eng.synthesize(tiny, Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA), out, /*costPerUnit=*/1, /*consume=*/true);
        std::cout << to_string(st) << "\n";
    }

    // --- single-thread throughput ---
    const int N = args.iters;
    std::mt19937_64 rng(1337);
    std::uniform_int_distribution<int> dist(0, 3); // core only
    auto randCore = [&]() { return (Particle)dist(rng); };

    uint64_t crc = 1469598103934665603ull;
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) {
        // Bias a bit towards valid known triads
        Triad tri;
        if ((i % 8) == 0)       tri = Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA);     // Iron
        else if ((i % 8) == 1)  tri = Triad::Canonical(Particle::VER, Particle::VER, Particle::VER);     // Biomass
        else if ((i % 8) == 2)  tri = Triad::Canonical(Particle::GLA, Particle::GLA, Particle::GLA);     // Water
        else if ((i % 8) == 3)  tri = Triad::Canonical(Particle::RIF, Particle::RIF, Particle::VER);     // Copper
        else if ((i % 8) == 4)  tri = Triad::Canonical(Particle::GLA, Particle::GLA, Particle::VER);     // Silicon
        else                    tri = Triad::Canonical(randCore(), randCore(), randCore());

        ElementId out{};
        if (args.noPersist) {
            auto pr = eng.preview(tri);
            if (pr.element) crc = fnv1a64(crc, *pr.element);
            else            crc = fnv1a64(crc, (uint64_t)pr.status);
        }
        else {
            auto st = eng.synthesize(bank, tri, out, /*costPerUnit=*/1, /*consume=*/true);
            if (st == SynthesizeStatus::OK) crc = fnv1a64(crc, out);
            else                            crc = fnv1a64(crc, (uint64_t)st);
        }
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double nsPer = (ms * 1e6) / double(N);
    std::cout << std::fixed << std::setprecision(3);
    std::cout << "[single] iters=" << N << " time=" << ms << " ms  ~" << nsPer << " ns/op"
        << "  crc=0x" << std::hex << crc << std::dec << "\n";

    // --- multi-thread (optional) ---
    if (args.threads > 1) {
        int T = args.threads;
        int per = N / T;
        std::atomic<uint64_t> crcAll{ 1469598103934665603ull };
        auto worker = [&](int tid) {
            std::mt19937_64 rng2(1337 + tid);
            std::uniform_int_distribution<int> d(0, 3);
            auto rc = [&]() { return (Particle)d(rng2); };
            uint64_t c = 1469598103934665603ull;
            for (int i = 0; i < per; i++) {
                Triad tri;
                if ((i % 5) == 0) tri = Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA);
                else            tri = Triad::Canonical(rc(), rc(), rc());
                ElementId out{};
                auto st = args.noPersist
                    ? (eng.preview(tri).element ? SynthesizeStatus::OK : SynthesizeStatus::UNKNOWN_TRIAD)
                    : eng.synthesize(bank, tri, out, 1, true);
                if (st == SynthesizeStatus::OK) c = fnv1a64(c, out);
                else                            c = fnv1a64(c, (uint64_t)st);
            }
            // fold
            uint64_t prev = crcAll.load();
            uint64_t want;
            do {
                want = fnv1a64(prev, c);
            } while (!crcAll.compare_exchange_weak(prev, want));
            };

        auto m0 = std::chrono::high_resolution_clock::now();
        std::vector<std::thread> threads;
        threads.reserve(T);
        for (int t = 0; t < T; t++) threads.emplace_back(worker, t);
        for (auto& th : threads) th.join();
        auto m1 = std::chrono::high_resolution_clock::now();
        double mms = std::chrono::duration<double, std::milli>(m1 - m0).count();
        double m_nsPer = (mms * 1e6) / double(per * T);
        std::cout << "[multi ] threads=" << T << " iters=" << (per * T) << " time=" << mms
            << " ms  ~" << m_nsPer << " ns/op  crc=0x" << std::hex << crcAll.load() << std::dec << "\n";
    }

    // small dump
    std::cout << "[reg] versionHash=0x" << std::hex << reg.versionHash() << std::dec << "\n";
    std::cout << "[done]\n";
    return 0;
}
