// RiftParticles.cpp
// (1) optional PCH (remove if you don’t use it for this TU)
// #include "pch.h"

#include "pch.h"
#include "../../Include/RiftParticles/RiftParticles.hpp"

#include <algorithm>
#include <functional>
#include <array>
#include <mutex>
#include <shared_mutex>
#include <optional>
#include <cstdint>

#if defined(RIFTPARTICLES_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#endif

namespace RiftParticles {

    // … everything else stays the same …

#if defined(RIFTPARTICLES_ENABLE_JSON)
    using nlohmann::json;   // ok *inside* the namespace, after the include (which is outside)
#endif

    // ---------- Triad helpers ----------

    static inline uint8_t toNibble(Particle p) { return static_cast<uint8_t>(p) & 0x0F; }

    Triad Triad::Canonical(Particle x, Particle y, Particle z) {
        std::array<Particle, 3> v{ x,y,z };
        std::sort(v.begin(), v.end(), [](Particle a, Particle b) { return toNibble(a) < toNibble(b); });
        return Triad{ v[0], v[1], v[2] };
    }

    uint32_t Triad::packed() const {
        // 0x00aa bbcc with 4-bit nibbles, already sorted
        return (uint32_t(toNibble(a)) << 8) | (uint32_t(toNibble(b)) << 4) | (uint32_t(toNibble(c)) << 0);
    }

    // ---------- Registry ----------

    void Registry::clear() {
        std::unique_lock lk(mtx_);
        triadToElement_.clear();
        elements_.clear();
        ver_++;
    }

    void Registry::addTriadMapping(Triad triad, ElementId eid) {
        auto key = Triad::Canonical(triad.a, triad.b, triad.c).packed();
        std::unique_lock lk(mtx_);
        triadToElement_[key] = eid;
        ver_++;
    }

    void Registry::addElementDef(const ElementDef& def) {
        std::unique_lock lk(mtx_);
        elements_[def.id] = def;
        ver_++;
    }

    std::optional<ElementId> Registry::elementForTriad(Triad triad) const {
        auto key = Triad::Canonical(triad.a, triad.b, triad.c).packed();
        std::shared_lock lk(mtx_);
        auto it = triadToElement_.find(key);
        if (it == triadToElement_.end()) return std::nullopt;
        return it->second;
    }

    const ElementDef* Registry::getElement(ElementId id) const {
        std::shared_lock lk(mtx_);
        auto it = elements_.find(id);
        if (it == elements_.end()) return nullptr;
        return &it->second;
    }

    uint64_t Registry::versionHash() const {
        std::shared_lock lk(mtx_);
        // Very cheap rolling hash: sizes + some keys; good enough for log sanity.
        uint64_t h = 1469598103934665603ull; // FNV offset
        auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
        mix(triadToElement_.size());
        mix(elements_.size());
        // fold a few entries
        size_t n = 0;
        for (auto& kv : triadToElement_) { mix((uint64_t(kv.first) << 32) ^ kv.second); if (++n > 8) break; }
        return h;
    }

    void Registry::swapIn(Registry&& other) {
        if (this == &other) return;
        std::unique_lock lk(mtx_);
        triadToElement_.swap(other.triadToElement_);
        elements_.swap(other.elements_);
        ver_++;
    }

    // ---------- Engine ----------

    PreviewResult Engine::preview(Triad triad) const {
        PreviewResult pr{};
        if (!IsCore(triad.a) || !IsCore(triad.b) || !IsCore(triad.c)) {
            pr.status = SynthesizeStatus::INVALID_PARTICLE;
            return pr;
        }
        auto e = reg_->elementForTriad(triad);
        if (!e) { pr.status = SynthesizeStatus::UNKNOWN_TRIAD; return pr; }
        pr.element = *e;
        return pr;
    }

    SynthesizeStatus Engine::synthesize(IParticleBank& bank,
        Triad triad,
        ElementId& outElement,
        int costPerUnit,
        bool consume) const
    {
        if (!IsCore(triad.a) || !IsCore(triad.b) || !IsCore(triad.c))
            return SynthesizeStatus::INVALID_PARTICLE;

        auto e = reg_->elementForTriad(triad);
        if (!e) return SynthesizeStatus::UNKNOWN_TRIAD;

        // Determine required counts per particle kind after canonical sort
        Triad canon = Triad::Canonical(triad.a, triad.b, triad.c);
        std::array<Particle, 3> kinds{ canon.a, canon.b, canon.c };
        // Collapse duplicates: up to 3 of same or 2+1.
        struct Need { Particle p; int qty; };
        std::array<Need, 3> needs{}; int n = 0;

        for (int i = 0; i < 3; i++) {
            if (i == 0 || kinds[i] != kinds[i - 1]) {
                needs[n++] = Need{ kinds[i], costPerUnit };
            }
            else {
                needs[n - 1].qty += costPerUnit;
            }
        }

        // Check availability
        for (int i = 0; i < n; i++) {
            if (bank.count(needs[i].p) < needs[i].qty)
                return SynthesizeStatus::INSUFFICIENT_PARTICLES;
        }

        // Consume atomically (all-or-nothing): simple best-effort — if any consume fails, rollback previous.
        if (consume) {
            int consumedIdx = -1;
            for (int i = 0; i < n; i++) {
                if (!bank.consume(needs[i].p, needs[i].qty)) {
                    // rollback
                    for (int j = i - 1; j >= 0; --j) bank.consume(needs[j].p, -needs[j].qty); // negative qty means "give back" if your impl supports; if not, handle in IParticleBank
                    return SynthesizeStatus::BANK_ERROR;
                }
                consumedIdx = i;
            }
            (void)consumedIdx;
        }

        outElement = *e;
        return SynthesizeStatus::OK;
    }

    // ---------- Optional JSON loader (off by default) ----------

#if defined(RIFTPARTICLES_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>

    using nlohmann::json;

    bool LoadParticlesTriadsFromJsonFiles(Registry& reg,
        const std::string& elements_v1_json_path)
    {
        std::ifstream f(elements_v1_json_path);
        if (!f) return false;
        json j; f >> j;

        Registry tmp;

        // elements_v1.json: { "triads": [ { "triad":"SOL+SOL+GLA", "id":"ELM_IRON", "name":"Iron", "types":[...] }, ... ] }
        if (!j.contains("triads") || !j["triads"].is_array()) return false;

        auto parsePid = [](const std::string& s)->Particle {
            if (s == "SOL") return Particle::SOL;
            if (s == "VER") return Particle::VER;
            if (s == "GLA") return Particle::GLA;
            if (s == "RIF") return Particle::RIF;
            if (s == "VOI") return Particle::VOI;
            if (s == "VAE") return Particle::VAE;
            if (s == "UMB") return Particle::UMB;
            return Particle::COUNT;
            };

        for (auto& e : j["triads"]) {
            const std::string tri = e.at("triad").get<std::string>(); // "SOL+SOL+GLA"
            const std::string idStr = e.at("id").get<std::string>();
            ElementId eid = std::hash<std::string>{}(idStr); // or decode if you store numeric
            ElementDef def; def.id = eid; def.name = e.value("name", idStr);
            if (e.contains("types")) {
                for (auto& t : e["types"]) def.types.push_back(t.get<std::string>());
            }
            tmp.addElementDef(def);

            // split triad
            std::array<std::string, 3> tok{}; size_t p0 = 0, k = 0;
            for (size_t i = 0; i <= tri.size() && k < 3; i++) {
                if (i == tri.size() || tri[i] == '+') {
                    tok[k++] = tri.substr(p0, i - p0);
                    p0 = i + 1;
                }
            }
            Particle a = parsePid(tok[0]), b = parsePid(tok[1]), c = parsePid(tok[2]);
            tmp.addTriadMapping(Triad::Canonical(a, b, c), eid);
        }

        reg.swapIn(std::move(tmp));
        return true;
    }

#else
    bool LoadParticlesTriadsFromJsonFiles(Registry&, const std::string&) { return false; }
#endif

} // namespace RiftParticles

// HOW TO USE
// 
//#include "RiftParticles/RiftParticles.hpp"
//using namespace RiftParticles;
//
//static Registry RP_REG;
//static Engine   RP_ENG(&RP_REG);
//
//struct Bank : IParticleBank {
//    // hook to your inventory counts
//    int count(Particle p) const override { /* ... */ return 0; }
//    bool consume(Particle p, int qty) override { /* ... */ return true; }
//};
//
//void BootParticles()
//{
//    // Option A: build from your elements_v1.json (triads only)
//    // #define RIFTPARTICLES_ENABLE_JSON and link nlohmann_json to enable this:
//    // LoadParticlesTriadsFromJsonFiles(RP_REG, ".\\data\\elements_v1.json");
//
//    // Option B: seed in code:
//    RP_REG.clear();
//    RP_REG.addElementDef({ 1001u, "Iron", {"Weapon","Armor","Structural"} });
//    RP_REG.addTriadMapping(Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA), 1001u);
//}
//
//void CraftElementExample()
//{
//    Bank bank;
//    ElementId out{};
//    auto status = RP_ENG.synthesize(bank, Triad::Canonical(Particle::SOL, Particle::SOL, Particle::GLA), out, /*costPerUnit=*/1, /*consume=*/true);
//    // status == OK -> out == "Iron"
//}
