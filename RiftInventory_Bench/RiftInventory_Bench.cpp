// RiftInventory_Bench.cpp
// Build: VS2022, /std:c++20, Release (/O2 /fp:fast /utf-8).
// Link: RiftParticles.lib, RiftElements.lib, RiftComponents.lib, RiftCrafting.lib (if separate),
//       RiftInventory.lib, RiftAbilities.lib

#include "pch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "include/RiftParticles/RiftParticles.hpp"
#include "include/RiftElements/RiftElements.hpp"
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftInventory/RiftInventory.hpp"
#include "include/RiftAbilities/RiftAbilitiesHooks.hpp"
#include "include/RiftAbilities/AbilityData.hpp"
#include "include/RiftAbilities/AbilityRuntime.hpp"

#include <nlohmann/json.hpp>
using nlohmann::json;

// ---------- shorthand ----------
namespace RP = RiftParticles;
namespace RE = RiftElements;
namespace RC = RiftComponents;
namespace RI = RiftInventory;
namespace RA = RiftAbilitiesRuntime;
using Hooks = RiftAbilities::Hooks;
using Vec3 = RiftAbilities::Vec3;
namespace RD = RiftAbilitiesData;

// ---------- CLI ----------
struct Args {
    std::string partsPath = ".\\data\\components\\parts_catalog_v1.json";
    std::string tripPath = ".\\data\\components\\equipment_triplets_v1.json";
    int  iters = 100000;   // ability exec loops
    int  threads = 8;        // inventory ops threads
};
static Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--parts") && i + 1 < argc)   a.partsPath = argv[++i];
        else if (!std::strcmp(argv[i], "--trip") && i + 1 < argc) a.tripPath = argv[++i];
        else if (!std::strcmp(argv[i], "--iters") && i + 1 < argc) a.iters = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) a.threads = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--help")) {
            std::cout << "RiftInventory_Bench [--parts parts_catalog_v1.json] [--trip equipment_triplets_v1.json] "
                "[--iters N] [--threads T]\n";
            std::exit(0);
        }
    }
    return a;
}

// ---------- helpers ----------
using Clock = std::chrono::steady_clock;
template<class F> static double bench_seconds(F&& f) { auto t0 = Clock::now(); f(); auto t1 = Clock::now(); return std::chrono::duration<double>(t1 - t0).count(); }
static inline uint64_t fnv1a64(uint64_t h, uint64_t v) { h ^= v; h *= 1099511628211ull; return h; }
static inline uint32_t IdFromStr(const std::string& s) { return (uint32_t)std::hash<std::string>{}(s); }
static void print_hw() { std::cout << "HW threads: " << std::thread::hardware_concurrency() << "\n"; }
static bool file_exists(const std::string& p) { std::ifstream f(p, std::ios::binary); return f.good(); }

// =======================================================
//                 PHASE A: PARTICLES (minimal seed)
// =======================================================
struct ParticlesPack {
    RP::Registry reg;
    RP::Engine   eng{ &reg };
    struct BenchBank : RP::IParticleBank {
        mutable std::mutex m; std::unordered_map<uint8_t, int> cnt;
        bool allow_negative_refund = true;
        int count(RP::Particle p) const override { std::lock_guard<std::mutex> lk(m); auto it = cnt.find((uint8_t)p); return it == cnt.end() ? 0 : it->second; }
        bool consume(RP::Particle p, int q) override {
            std::lock_guard<std::mutex> lk(m);
            int& c = cnt[(uint8_t)p];
            if (q >= 0) { if (c < q) return false; c -= q; return true; }
            if (!allow_negative_refund) return false; c -= q; return true;
        }
        void add(RP::Particle p, int q) { std::lock_guard<std::mutex> lk(m); cnt[(uint8_t)p] += q; }
    } bank;
};
static void SeedParticlesMinimal(RP::Registry& reg) {
    reg.clear();
    auto eid = [](const char* s)->RP::ElementId { return (RP::ElementId)std::hash<std::string>{}(s); };
    reg.addElementDef({ eid("ELM_IRON"),  "Iron",  {"Weapon","Armor","Structural"} });
    reg.addElementDef({ eid("ELM_WATER"), "Water", {"Consumable"} });
    reg.addTriadMapping(RP::Triad::Canonical(RP::Particle::SOL, RP::Particle::SOL, RP::Particle::GLA), eid("ELM_IRON"));
    reg.addTriadMapping(RP::Triad::Canonical(RP::Particle::GLA, RP::Particle::GLA, RP::Particle::GLA), eid("ELM_WATER"));
}

// =======================================================
//                 PHASE B: ELEMENTS (minimal T2)
// =======================================================
struct ElementsPack {
    RE::Registry reg;
    RE::Engine   eng{ &reg };
    struct Bank : RE::IMaterialBank {
        mutable std::mutex mx;
        std::unordered_map<RE::ElementId, int>  elem;
        std::unordered_map<RE::MaterialId, int> mat;
        int countElement(RE::ElementId e) const override { std::lock_guard<std::mutex> lk(mx); auto it = elem.find(e); return it == elem.end() ? 0 : it->second; }
        bool consumeElement(RE::ElementId e, int q) override { std::lock_guard<std::mutex> lk(mx); int& c = elem[e]; if (q >= 0) { if (c < q) return false; c -= q; return true; } c -= q; return true; }
        int countMaterial(RE::MaterialId m) const override { std::lock_guard<std::mutex> lk(mx); auto it = mat.find(m); return it == mat.end() ? 0 : it->second; }
        bool consumeMaterial(RE::MaterialId m, int q) override { std::lock_guard<std::mutex> lk(mx); int& c = mat[m]; if (q >= 0) { if (c < q) return false; c -= q; return true; } c -= q; return true; }
        bool grantMaterial(RE::MaterialId m, int q) override { std::lock_guard<std::mutex> lk(mx); mat[m] += q; return true; }
        void addElem(const std::string& id, int q) { elem[IdFromStr(id)] += q; }
        void addMat(const std::string& id, int q) { mat[IdFromStr(id)] += q; }
    } bank;
};
static void SeedElementsMinimal(RE::Registry& reg) {
    using RE::MaterialKind; using RE::Catalyst;
    reg.clear();
    RE::MaterialDef eIron{ IdFromStr("ELM_IRON"), "ELM_IRON", MaterialKind::Element, 1, {"Weapon","Armor"} };
    reg.addMaterialDef(eIron);
    reg.addMaterialDef({ IdFromStr("ORE_IRON_T2"), "ORE_IRON_T2", MaterialKind::Ore, 2, {} });
    reg.addMaterialDef({ IdFromStr("BAR_IRON_T2"), "BAR_IRON_T2", MaterialKind::Bar, 2, {} });
    reg.addMatterRecipe({ eIron.id, Catalyst::SOL, IdFromStr("ORE_IRON_T2") });
    reg.addRefineRecipe({ IdFromStr("ORE_IRON_T2"), IdFromStr("ORE_IRON_T2"), Catalyst::SOL, IdFromStr("BAR_IRON_T2") });
}

// =======================================================
//                 PHASE C: COMPONENTS
// =======================================================
struct CatMem : RC::IPartsCatalog {
    std::unordered_map<RC::PartId, RC::PartInfo> map;
    std::optional<RC::PartInfo> get(RC::PartId id) const override {
        auto it = map.find(id); if (it == map.end()) return std::nullopt; return it->second;
    }
};
struct TripMem : RC::ITriplets {
    std::unordered_map<std::string, RC::TripletSpec> map;
    std::optional<RC::TripletSpec> get(const std::string& k) const override {
        auto it = map.find(k); if (it == map.end()) return std::nullopt; return it->second;
    }
};
static RC::PartId PartIdFromStr(const std::string& s) { return (RC::PartId)std::hash<std::string>{}(s); }

static bool LoadPartsJSON(CatMem& cat, const std::string& partsPath) {
    if (!file_exists(partsPath)) return false;
    std::ifstream f(partsPath); json j; f >> j;
    if (!j.contains("parts") || !j["parts"].is_array()) return false;
    for (auto& p : j["parts"]) {
        RC::PartInfo info{};
        std::string sid = p.at("id").get<std::string>();
        info.id = PartIdFromStr(sid);
        info.family = p.at("family").get<std::string>();
        info.name = p.value("name", sid);
        info.form_factor = p.value("form_factor", "");
        info.handed = p.value("handed", "");
        info.tier = (uint8_t)p.value("tier", 0);
        info.req_level = p.value("req_level", 1);
        if (p.contains("type_tags"))      for (auto& t : p["type_tags"])      info.type_tags.push_back(t.get<std::string>());
        if (p.contains("resonance_tags")) for (auto& t : p["resonance_tags"]) info.resonance_tags.push_back(t.get<std::string>());
        cat.map.emplace(info.id, std::move(info));
    }
    return true;
}
static bool LoadTripletsJSON(TripMem& trip, const std::string& tripPath) {
    if (!file_exists(tripPath)) return false;
    std::ifstream f(tripPath); json j; f >> j;
    if (!j.contains("classes") || !j["classes"].is_array()) return false;
    for (auto& c : j["classes"]) {
        RC::TripletSpec t{};
        t.klass = c.at("class").get<std::string>();
        auto ps = c.at("parts");
        t.parts[0] = RC::TripletSlot{ ps[0]["slot"].get<std::string>(), ps[0]["family"].get<std::string>() };
        t.parts[1] = RC::TripletSlot{ ps[1]["slot"].get<std::string>(), ps[1]["family"].get<std::string>() };
        t.parts[2] = RC::TripletSlot{ ps[2]["slot"].get<std::string>(), ps[2]["family"].get<std::string>() };
        if (c.contains("tier_weighting")) {
            t.wCore = c["tier_weighting"].value("CORE", 0.5);
            t.wHandling = c["tier_weighting"].value("HANDLING", 0.3);
            t.wMod = c["tier_weighting"].value("MODIFIER", 0.2);
        }
        trip.map[t.klass] = t;
    }
    return true;
}
static void SeedComponentsMinimal(CatMem& cat, TripMem& trip) {
    RC::TripletSpec t{};
    t.klass = "BladeWeapon";
    t.parts[0] = RC::TripletSlot{ "CORE",     "EdgeCore" };
    t.parts[1] = RC::TripletSlot{ "HANDLING", "Grip" };
    t.parts[2] = RC::TripletSlot{ "MOD",      "Guard" };
    trip.map[t.klass] = t;

    auto addPart = [&](const char* id, const char* name, const char* fam, const char* ff, const char* handed, int tier) {
        RC::PartInfo pi{}; pi.id = PartIdFromStr(id); pi.name = name; pi.family = fam; pi.form_factor = ff; pi.handed = handed; pi.tier = tier; pi.req_level = 1;
        cat.map.emplace(pi.id, std::move(pi));
        };
    addPart("BLD_IRON_T2_M_L_1H", "Iron Blade (T2)", "EdgeCore", "Medium", "1H", 2);
    addPart("HLT_VERD_T3_L_1H", "Verdant Grip (T3)", "Grip", "Light", "1H", 3);
    addPart("GRD_QTZ_T2_M", "Quartz Guard (T2)", "Guard", "Medium", "", 2);
}

// =======================================================
//            PHASE D: INVENTORY (new API) + JSON
// =======================================================
static inline void InventoryPhase(RC::Engine& compEng, TripMem& trip, CatMem& cat, int threads) {
    std::cout << "[D] Inventory (new API: materials/parts/equipment/consumables/blueprints)\n";

    const uint32_t NINV = 20000;
    const uint32_t T = std::max(1, threads);

    // Pools by family for a known class
    const std::string klass = "BladeWeapon";
    auto tSpecOpt = trip.get(klass);
    if (!tSpecOpt) { std::cerr << "  triplets missing " << klass << "\n"; return; }
    const auto& tSpec = *tSpecOpt;

    auto poolForFamily = [&](const std::string& fam)->std::vector<RC::PartId> {
        std::vector<RC::PartId> out; out.reserve(128);
        for (auto& kv : cat.map) if (kv.second.family == fam) out.push_back(kv.first);
        return out;
        };
    auto corePool = poolForFamily(tSpec.parts[0].family);
    auto handPool = poolForFamily(tSpec.parts[1].family);
    auto modPool = poolForFamily(tSpec.parts[2].family);
    if (corePool.empty() || handPool.empty() || modPool.empty()) {
        std::cerr << "  insufficient parts for class " << klass << "\n"; return;
    }

    // helpers for stacks/defs
    const RI::MatId MAT_BAR_IRON_T2 = RI::MatIdFromStr("BAR_IRON_T2");
    const RI::DefId DEF_HP = RI::DefIdFromStr("POTION_HP_SMALL");
    const RI::DefId DEF_BP_BLADE = RI::DefIdFromStr("BLUEPRINT_BLADEWEAPON_T2");

    // create many inventories bound to components
    std::vector<std::unique_ptr<RI::Inventory>> invs;
    invs.reserve(NINV);

    double t_create = bench_seconds([&] {
        for (uint32_t i = 0; i < NINV; i++) {
            invs.emplace_back(std::make_unique<RI::Inventory>(&trip, &cat, &compEng));
        }
        });
    std::cout << "  [D1] create: " << t_create << " s | invs/sec=" << (double)NINV / t_create << "\n";

    // seed stacks/parts
    double t_seed = bench_seconds([&] {
        for (uint32_t i = 0; i < NINV; i++) {
            auto& inv = *invs[i];
            inv.addMaterial(MAT_BAR_IRON_T2, 200);
            inv.addConsumable(DEF_HP, 20);
            inv.addBlueprint(DEF_BP_BLADE, 3);
            for (int k = 0; k < 5; k++) {
                inv.addPart(corePool[(i + k) % corePool.size()]);
                inv.addPart(handPool[(i + k) % handPool.size()]);
                inv.addPart(modPool[(i + k) % modPool.size()]);
            }
        }
        });
    std::cout << "  [D2] seed stacks/parts: " << t_seed << " s\n";

    // assemble/swap/dismantle in parallel
    std::atomic<uint64_t> assembled{ 0 }, swapped{ 0 }, dismantled{ 0 };
    double t_ops = bench_seconds([&] {
        std::vector<std::thread> pool; pool.reserve(T);
        for (uint32_t t = 0; t < T; t++) {
            pool.emplace_back([&, t] {
                std::mt19937_64 rng(1337 + t);
                std::uniform_int_distribution<size_t> rc(0, corePool.size() - 1);
                std::uniform_int_distribution<size_t> rh(0, handPool.size() - 1);
                std::uniform_int_distribution<size_t> rm(0, modPool.size() - 1);
                for (uint32_t i = t; i < NINV; i += T) {
                    auto& inv = *invs[i];
                    RI::Delta d;

                    RC::PartId c = corePool[rc(rng)];
                    RC::PartId h = handPool[rh(rng)];
                    RC::PartId m = modPool[rm(rng)];
                    auto [st, iidOpt] = inv.assemble(klass, c, h, m, /*playerLevel*/120, &d);
                    if (st == RI::Status::OK && iidOpt) {
                        assembled++;
                        RC::PartId newH = handPool[rh(rng)];
                        auto [st2, iid2] = inv.swapPart(*iidOpt, "HANDLING", newH, 120, &d);
                        if (st2 == RI::Status::OK) swapped++;
                        if ((i & 7) == 0) { auto st3 = inv.dismantle(*iidOpt, &d); if (st3 == RI::Status::OK) dismantled++; }
                    }

                    inv.useConsumable(DEF_HP, 1, &d);
                    inv.removeBlueprint(DEF_BP_BLADE, 1, &d);
                }
                });
        }
        for (auto& th : pool) th.join();
        });
    std::cout << "  [D3] ops: " << t_ops << " s | assembled=" << assembled.load()
        << " swapped=" << swapped.load() << " dismantled=" << dismantled.load() << "\n";

    // JSON serialize/deserialize
    uint64_t bytes_total = 0;
    std::vector<std::string> jsons; jsons.resize(NINV);
    double t_ser = bench_seconds([&] {
        for (uint32_t i = 0; i < NINV; i++) { jsons[i] = invs[i]->toJson(); bytes_total += (uint64_t)jsons[i].size(); }
        });
    std::vector<std::unique_ptr<RI::Inventory>> invs2; invs2.reserve(NINV);
    double t_des = bench_seconds([&] {
        for (uint32_t i = 0; i < NINV; i++) {
            auto inv = std::make_unique<RI::Inventory>(&trip, &cat, &compEng);
            (void)inv->fromJson(jsons[i]);
            invs2.emplace_back(std::move(inv));
        }
        });
    std::cout << "  [D4] serialize:   " << t_ser << " s | invs/sec=" << (double)NINV / t_ser
        << " | total=" << std::fixed << std::setprecision(2) << (double(bytes_total) / (1024.0 * 1024.0)) << " MiB\n";
    std::cout << "  [D5] deserialize: " << t_des << " s | invs/sec=" << (double)NINV / t_des << "\n";
}
// add once near the top
static bool load_json_file(const std::string& path, json& j) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string s((std::istreambuf_iterator<char>(f)), {});
    try {
        j = json::parse(s, nullptr, /*allow_exceptions=*/true, /*ignore_comments=*/true);
        return true;
    }
    catch (const std::exception& e) {
        std::cout << "[E] JSON parse error at " << path << ": " << e.what() << "\n";
        return false;
    }
}

// =======================================================
//            PHASE E: Abilities — JSON loader + fallback
// =======================================================

// Load rift_statuses_v1.json into name->(id,duration,data)
static bool LoadStatuses(const std::string& path,
    std::unordered_map<std::string, uint32_t>& name2id,
    std::unordered_map<std::string, RD::StatusApplyData>& defaults)
{
    json j;
    if (!load_json_file(path, j)) return false;
    const auto& S = j.contains("statuses") && j["statuses"].is_object() ? j["statuses"] : json::object();
    for (auto it = S.begin(); it != S.end(); ++it) {
        const std::string name = it.key();
        const auto& obj = it.value();
        uint32_t id = obj.value("id", 0u);
        float dur = obj.value("duration_s", 0.0f);
        float data = 0.0f;
        if (obj.contains("data") && obj["data"].is_object()) {
            for (auto jt = obj["data"].begin(); jt != obj["data"].end(); ++jt) {
                if (jt.value().is_number()) { data = jt.value().get<float>(); break; }
            }
        }
        if (id) { name2id[name] = id; defaults[name] = RD::StatusApplyData{ dur, data }; }
    }
    return !name2id.empty();
}


// Load a single abilities pack file (player/universal etc) — only fields needed by runtime
static bool LoadAbilitiesPackFromFile(const std::string& path, RD::Pack& out) {
    json j;
    if (!load_json_file(path, j)) return false;
    if (!j.contains("abilities") || !j["abilities"].is_array()) return false;

    for (const auto& A : j["abilities"]) {
        RD::Ability a{};
        a.idPath = A.value("id_path", "");
        if (a.idPath.empty()) continue;
        a.idHash = (uint32_t)std::hash<std::string>{}(a.idPath);
        a.name = A.value("name", a.idPath);
        a.className = A.value("class", "");
        a.level = A.value("level", 0);

        const auto COST = A.value("cost", json::object());
        const auto FLAGS = A.value("flags", json::object());
        const auto TUNING = A.value("tuning", json::object());

        a.willCost = COST.value("will", 0.0f);
        a.cooldownS = A.value("cooldown_s", 0.0f);
        a.critBonus = FLAGS.value("crit_bonus", 0.0f);

        a.tuning.scalarVsBase = TUNING.value("scalar_vs_class_base",
            TUNING.value("scalar_vs_sb", 1.0f));
        const auto B = TUNING.value("bundle", json::object());
        a.tuning.bundle.physical = B.value("physical", 0.0f);
        a.tuning.bundle.radiant = B.value("radiant", 0.0f);
        a.tuning.bundle.shock = B.value("shock", 0.0f);
        a.tuning.bundle.nature = B.value("nature", 0.0f);
        a.tuning.bundle.frost = B.value("frost", 0.0f);
        a.tuning.bundle.voidd = B.value("void", 0.0f);

        // applies / consumes
        if (FLAGS.contains("applies"))
            for (auto& s : FLAGS["applies"]) a.applies.push_back(s.get<std::string>());
        if (FLAGS.contains("consumes"))
            for (auto& s : FLAGS["consumes"]) a.consumes.push_back(s.get<std::string>());
        if (A.contains("applies"))
            for (auto& s : A["applies"]) a.applies.push_back(s.get<std::string>());
        if (A.contains("consumes"))
            for (auto& s : A["consumes"]) a.consumes.push_back(s.get<std::string>());

        if (TUNING.contains("consume_muls") && TUNING["consume_muls"].is_object())
            for (auto& kv : TUNING["consume_muls"].items())
                a.tuning.consumeMuls[kv.key()] = kv.value().get<float>();

        // per-status overrides
        if (A.contains("statuses") && A["statuses"].is_object()) {
            for (auto it = A["statuses"].begin(); it != A["statuses"].end(); ++it) {
                RD::StatusApplyData sd{};
                sd.durationS = it.value().value("duration_s", 0.0f);
                if (it.value().contains("data") && it.value()["data"].is_object()) {
                    for (auto jt = it.value()["data"].begin(); jt != it.value()["data"].end(); ++jt) {
                        if (jt.value().is_number()) { sd.data = jt.value().get<float>(); break; }
                    }
                }
                a.applyExtra[it.key()] = sd;
            }
        }

        // variants → pick All, else first available family
        RD::Variant v{}; bool set = false;
        if (A.contains("variants") && A["variants"].is_object()) {
            const auto& V = A["variants"];
            auto pick = [&](const json& obj) {
                if (obj.contains("Radial")) { v.kind = RD::DeliveryKind::Radial; auto R = obj["Radial"]; v.radiusM = R.value("radius_m", 0.0f); v.minPct = R.value("min_pct", 1.0f); }
                else if (obj.contains("RayBox")) { v.kind = RD::DeliveryKind::RayBox; auto R = obj["RayBox"]; v.rangeM = R.value("range_m", 2.5f); v.arcDeg = R.value("arc_deg", 20.f); }
                else if (obj.contains("Projectile")) { v.kind = RD::DeliveryKind::Projectile; auto R = obj["Projectile"]; v.rangeM = R.value("range_m", 25.0f); }
                else if (obj.contains("Cone")) { v.kind = RD::DeliveryKind::Cone; auto R = obj["Cone"]; v.rangeM = R.value("range_m", 4.0f); v.arcDeg = R.value("arc_deg", 120.f); }
                else if (obj.contains("SelfCast")) { v.kind = RD::DeliveryKind::SelfCast; }
                else if (obj.contains("PBAoE") || obj.contains("SelfPBAoE")) { v.kind = RD::DeliveryKind::SelfPBAoE; }
                else if (obj.contains("GroundTarget") || obj.contains("RadialOrGround") || obj.contains("ProjectileGround") || obj.contains("ProjectileBeacon")) { v.kind = RD::DeliveryKind::GroundTarget; }
                else { v.kind = RD::DeliveryKind::SelfCast; }
                set = true;
                };
            if (V.contains("All")) pick(V["All"]);
            else {
                for (auto it = V.begin(); it != V.end() && !set; ++it) if (it.value().is_object()) pick(it.value());
            }
        }
        if (!set) { v.kind = RD::DeliveryKind::SelfCast; }
        a.variants["All"] = v;

        out.byId[a.idHash] = std::move(a);
    }
    return !out.byId.empty();
}


// seed (fallback) if JSON missing
static std::shared_ptr<RD::Pack> SeedAbilitiesPackFallback() {
    auto P = std::make_shared<RD::Pack>();
    P->schema = "bench.seed";
    P->audience = RD::Audience::Player;

    auto mk = [](const std::string& id, const char* name, float will, float cd, float scalarVsBase,
        float phys, float rad, float crit = 0.0f)->RD::Ability {
            RD::Ability A{};
            A.idPath = id; A.idHash = (uint32_t)std::hash<std::string>{}(id); A.name = name;
            A.className = "Solar"; A.level = 1; A.willCost = will; A.cooldownS = cd; A.critBonus = crit;
            A.tuning.scalarVsBase = scalarVsBase;
            A.tuning.bundle = RD::Bundle{ phys, rad, 0,0,0,0 };
            return A;
        };
    // Coronal Pulse
    {
        RD::Ability A = mk("player/solar/L1_Coronal_Pulse", "Coronal Pulse", 10, 3.5f, 0.80f, 0.5f, 0.5f);
        A.applies = { "Searing" };
        A.applyExtra["Searing"] = RD::StatusApplyData{ 4.0f, 1.08f };
        RD::Variant v{}; v.kind = RD::DeliveryKind::Radial; v.radiusM = 3.5f; v.minPct = 0.60f;
        A.variants["All"] = v; P->byId[A.idHash] = std::move(A);
    }
    // Sunlance
    {
        RD::Ability A = mk("player/solar/L1_Sunlance", "Sunlance", 18, 7.5f, 2.40f, 0.5f, 0.5f, 0.10f);
        A.tuning.consumeMuls["Searing"] = 1.25f;
        RD::Variant v{}; v.kind = RD::DeliveryKind::RayBox; v.rangeM = 2.8f; v.arcDeg = 20.f;
        A.variants["All"] = v; P->byId[A.idHash] = std::move(A);
    }
    return P;
}

// build a status resolver from a map
static RD::StatusResolver MakeResolverFrom(const std::unordered_map<std::string, uint32_t>& n2id,
    const std::unordered_map<std::string, RD::StatusApplyData>& defs)
{
    RD::StatusResolver SR;
    SR.toId = [n2id](const std::string& n)->uint32_t {
        auto it = n2id.find(n); return (it == n2id.end() ? 0 : it->second);
        };
    SR.defaults = [defs](const std::string& n)->std::optional<RD::StatusApplyData> {
        auto it = defs.find(n); if (it == defs.end()) return std::nullopt; return it->second;
        };
    return SR;
}

// =======================================================
//                      MAIN
// =======================================================
int main(int argc, char** argv) {
    Args args = parseArgs(argc, argv);
    std::cout << "RiftInventory_Bench — integrated pipeline (Particles->Elements->Components->Inventory->Abilities)\n";
    print_hw();
    std::cout << "Config: iters=" << args.iters << " threads=" << args.threads << "\n";

    // ---- Particles ----
    ParticlesPack Pk; SeedParticlesMinimal(Pk.reg);
    Pk.bank.add(RP::Particle::SOL, 1'000'000);
    Pk.bank.add(RP::Particle::GLA, 1'000'000);
    Pk.bank.add(RP::Particle::VER, 1'000'000);
    std::cout << "[A] Particles: versionHash=0x" << std::hex << Pk.reg.versionHash() << std::dec << "\n";

    // ---- Elements ----
    ElementsPack Ek; SeedElementsMinimal(Ek.reg);
    Ek.bank.addElem("ELM_IRON", 2'000'000);
    Ek.bank.addMat("ORE_IRON_T2", 1'000'000);
    {
        RE::GateContext g{ "SMELT", 20 }; RE::MaterialId out{};
        auto st = Ek.eng.fuseElementToMatter(Ek.bank, IdFromStr("ELM_IRON"), RE::Catalyst::SOL, g, 1, out);
        std::cout << "  [sanity] Elements.FUSION: " << (st == RE::Status::OK ? "OK" : "FAIL") << "\n";
    }

    // ---- Components ----
    CatMem cat; TripMem trip;
    bool okParts = LoadPartsJSON(cat, args.partsPath);
    bool okTrips = LoadTripletsJSON(trip, args.tripPath);
    if (!okParts || !okTrips) { std::cout << "  [components] JSON missing; seeding minimal\n"; SeedComponentsMinimal(cat, trip); }
    RC::Engine compEng(&trip, &cat);
    std::cout << "[C] Components: parts=" << cat.map.size() << " classes=" << trip.map.size() << "\n";

    // ---- Inventory (new API) ----
    InventoryPhase(compEng, trip, cat, args.threads);

    // ---- Abilities (JSON → runtime) ----
    std::unordered_map<std::string, uint32_t> statusId;
    std::unordered_map<std::string, RD::StatusApplyData> statusDef;
    RD::Pack playerPack; playerPack.schema = "rift_player_abilities.v1"; playerPack.audience = RD::Audience::Player;

    bool stsOK = LoadStatuses(".\\data\\abilities\\rift_statuses_v1.json", statusId, statusDef);
    bool uniOK = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_universal_abilities_v1.json", playerPack);
    bool plyOK = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_player_abilities_v1.json", playerPack);

    auto Apack = std::make_shared<RD::Pack>(playerPack);
    RD::StatusResolver SR = stsOK ? MakeResolverFrom(statusId, statusDef)
        : RD::StatusResolver{};

    if (!stsOK || (!uniOK && !plyOK)) {
        std::cout << "[E] Abilities JSON not found/invalid — using fallback seed.\n";
        Apack = SeedAbilitiesPackFallback();
        // fallback resolver with searing
        statusId["Searing"] = 4097;
        statusDef["Searing"] = RD::StatusApplyData{ 4.0f, 1.08f };
        SR = MakeResolverFrom(statusId, statusDef);
    }
    else {
        std::cout << "[E] Abilities JSON loaded: "
            << "statuses=" << statusId.size()
            << " abilities=" << Apack->byId.size() << "\n";
    }

    // ---- Hooks & micro-sim ----
    struct DamageStats { std::atomic<uint64_t> hits{ 0 }; std::atomic<double> phys{ 0 }, rad{ 0 }; } dmg;
    auto H = [&]() {
        Hooks h{};
        h.get_weapon_class = [](RiftAbilities::EntityID) { return RiftAbilities::WeaponClass::Melee; };
        h.get_class_base = [](RiftAbilities::EntityID, const char* cls)->float { return (std::strcmp(cls, "Solar") == 0) ? 50.0f : 100.0f; };
        h.get_actor_pos = [](RiftAbilities::EntityID) { return Vec3{ 0,0,0 }; };
        h.get_actor_forward = [](RiftAbilities::EntityID) { return Vec3{ 0,1,0 }; };
        h.spend_will = [](RiftAbilities::EntityID, float) { return true; };
        h.on_cooldown = [](RiftAbilities::EntityID, RiftAbilities::AbilityId) { return false; };
        h.start_cooldown = [](RiftAbilities::EntityID, RiftAbilities::AbilityId, float) {};
        h.roll_crit = [](RiftAbilities::EntityID, RiftAbilities::AbilityId, uint64_t tick, float bonus) { return ((tick % 10ull) == 0ull) || (bonus >= 0.10f); };
        h.crit_multiplier = []() { return 1.5f; };
        h.query_cone = [](RiftAbilities::EntityID, float, float) { std::vector<RiftAbilities::EntityID> v; for (uint64_t i = 1; i <= 24; i++) v.push_back(i); return v; };
        h.query_radial = [](RiftAbilities::EntityID, Vec3 c, float r) {
            std::vector<RiftAbilities::RadialHit> v; v.reserve(24);
            const float rr = std::min(r, 4.0f);
            for (uint64_t i = 1; i <= 24; i++) { float a = float(i) / 24.f * 6.283185307f; Vec3 p{ std::cos(a) * rr,std::sin(a) * rr,0 }; float d = std::hypot(p.x - c.x, p.y - c.y); v.push_back({ i,d,p }); }
            return v;
            };
        h.raycast = [](RiftAbilities::EntityID, Vec3, Vec3, uint32_t) { return RiftAbilities::ProjectileImpact{ true, (RiftAbilities::EntityID)999ull, Vec3{0,2,0} }; };
        h.apply_damage = [&](RiftAbilities::EntityID, RiftAbilities::EntityID, const RiftAbilities::DamageSpec& ds) {
            dmg.hits.fetch_add(1, std::memory_order_relaxed);
            if (ds.flags & RiftAbilities::Dmg_Physical) dmg.phys.fetch_add(ds.amount, std::memory_order_relaxed);
            if (ds.flags & RiftAbilities::Dmg_Radiant)  dmg.rad.fetch_add(ds.amount, std::memory_order_relaxed);
            };
        // status map
        struct SMap { std::mutex m; std::unordered_map<RiftAbilities::EntityID, std::unordered_map<RiftAbilities::StatusId, int>> st; };
        static SMap sm;
        h.apply_status = [](RiftAbilities::EntityID t, RiftAbilities::StatusId id, float, float) { std::lock_guard<std::mutex> lk(sm.m); sm.st[t][id] += 1; };
        h.has_status = [](RiftAbilities::EntityID t, RiftAbilities::StatusId id) { std::lock_guard<std::mutex> lk(sm.m); auto it = sm.st.find(t); if (it == sm.st.end()) return false; return it->second.count(id) != 0; };
        h.remove_status = [](RiftAbilities::EntityID t, RiftAbilities::StatusId id) { std::lock_guard<std::mutex> lk(sm.m); auto it = sm.st.find(t); if (it == sm.st.end()) return; it->second.erase(id); };
        h.push_fx = [](RiftAbilities::EntityID, const RiftAbilities::AbilityFX&) {};
        h.say = [](RiftAbilities::EntityID, const char*) {};
        return h;
        }();

    // choose two player-caster ids (from your JSON)
    const uint32_t A_CP = (uint32_t)std::hash<std::string>{}("player/solar/L1_Coronal_Pulse");
    const uint32_t A_SUN = (uint32_t)std::hash<std::string>{}("player/solar/L1_Sunlance");
    RA::ExecCtx ectx{ /*caster*/ 42, /*abilityId*/ 0, /*weaponClass*/ "All", /*tick*/ 0 };

    const int N = args.iters;
    uint64_t crc = 1469598103934665603ull;
    double t_abil = bench_seconds([&] {
        for (int i = 0; i < N; i++) {
            const uint32_t id = (i & 1) ? A_SUN : A_CP;
            if (Apack->byId.find(id) == Apack->byId.end()) continue; // skip if file doesn't have it
            ectx.abilityId = id;
            ectx.tick = (uint64_t)i;
            RA::Execute(*Apack, ectx, H, SR);
            crc = fnv1a64(crc, (uint64_t)id);
        }
        });
    std::cout << "[E] Abilities: iters=" << N << " time=" << std::fixed << std::setprecision(3) << t_abil
        << " s  ~" << std::setprecision(1) << ((double)N / std::max(1e-9, t_abil)) << " execs/sec\n";
    std::cout << "    hits=" << dmg.hits.load()
        << " phys=" << std::fixed << std::setprecision(1) << dmg.phys.load()
        << " rad=" << std::fixed << std::setprecision(1) << dmg.rad.load()
        << "  crc=0x" << std::hex << crc << std::dec << "\n";

    std::cout << "\n[done]\n";
    return 0;
}
