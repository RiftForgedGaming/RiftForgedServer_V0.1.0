// RiftInventory_Bench.cpp
// Build: VS2022, /std:c++20, Release (/O2 /fp:fast /utf-8).
// Link: RiftParticles.lib, RiftElements.lib, RiftComponents.lib, RiftCrafting.lib, RiftInventory.lib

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

// Core Types
#include "include/RiftShared/Entity.hpp"
// Libraries needed for Inventory flow
#include "include/RiftParticles/RiftParticles.hpp"
#include "include/RiftElements/RiftElements.hpp"
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftInventory/RiftInventory.hpp"
#include "include/RiftBag/RiftBag.hpp"
// Removed unused Abilities/Physics headers
#include <nlohmann/json.hpp>
using nlohmann::json;

// ---------- shorthand ----------
namespace RP = RiftParticles;
namespace RE = RiftElements;
namespace RC = RiftComponents;
namespace RI = RiftInventory;
namespace RB = RiftBag;

// =======================================================
// A. CLI / HELPERS (Declarations and Definitions)
// =======================================================

// --- CLI Structure (CLEANED) ---
struct Args {
	std::string partsPath = ".\\data\\components\\parts_catalog_v1.json";
	std::string tripPath = ".\\data\\components\\equipment_triplets_v1.json";
	int iters = 2000000000;
	int threads = 8;
};

// --- Helper Functions ---
using Clock = std::chrono::steady_clock;
template<class F> static double bench_seconds(F&& f) { auto t0 = Clock::now(); f(); auto t1 = Clock::now(); return std::chrono::duration<double>(t1 - t0).count(); }
static inline uint64_t fnv1a64(uint64_t h, uint64_t v) { h ^= v; h *= 1099511628211ull; return h; }
static inline uint32_t IdFromStr(const std::string& s) { return (uint32_t)std::hash<std::string>{}(s); }
static void print_hw() { std::cout << "HW threads: " << std::thread::hardware_concurrency() << "\n"; }
static bool file_exists(const std::string& p) { std::ifstream f(p, std::ios::binary); return f.good(); }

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

static Args parseArgs(int argc, char** argv) {
	Args a;
	for (int i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--parts") && i + 1 < argc) a.partsPath = argv[++i];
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

// =======================================================
// B. PHASE A: PARTICLES
// =======================================================
struct ParticlesPack {
	RP::Registry reg;
	RP::Engine eng{ &reg };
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
	reg.addElementDef({ eid("ELM_IRON"), "Iron", {"Weapon","Armor","Structural"} });
	reg.addElementDef({ eid("ELM_WATER"), "Water", {"Consumable"} });
	reg.addTriadMapping(RP::Triad::Canonical(RP::Particle::SOL, RP::Particle::SOL, RP::Particle::GLA), eid("ELM_IRON"));
	reg.addTriadMapping(RP::Triad::Canonical(RP::Particle::GLA, RP::Particle::GLA, RP::Particle::GLA), eid("ELM_WATER"));
}

// =======================================================
// C. PHASE B: ELEMENTS
// =======================================================
struct ElementsPack {
	RE::Registry reg;
	RE::Engine eng{ &reg };
	struct Bank : RE::IMaterialBank {
		mutable std::mutex mx;
		std::unordered_map<RE::ElementId, int> elem;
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
// D. PHASE C: COMPONENTS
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
		if (p.contains("type_tags")) for (auto& t : p["type_tags"]) info.type_tags.push_back(t.get<std::string>());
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
	t.parts[0] = RC::TripletSlot{ "CORE", "EdgeCore" };
	t.parts[1] = RC::TripletSlot{ "HANDLING", "Grip" };
	t.parts[2] = RC::TripletSlot{ "MOD", "Guard" };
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
// E. MOCK VALIDATOR for RiftBag
// =======================================================
struct MockBagValidator : RB::IValidator {
	bool canPerformArmor(std::uint32_t def, RB::Armor slot, int playerLevel, std::string* why) const override {
		if (playerLevel < 10) {
			if (why) *why = "Level too low";
			return false;
		}
		return true;
	}
	bool canPerformWeapon(std::uint32_t def, std::uint8_t loadout, RB::SetAB set, RB::Hand hand,
		int playerLevel, std::string* why) const override {
		if (playerLevel < 10) {
			if (why) *why = "Level too low";
			return false;
		}
		return true;
	}
};

// =======================================================
// F. PHASE D: INVENTORY BENCHMARK LOGIC
// =======================================================
static inline void InventoryPhase(RC::Engine& compEng, TripMem& trip, CatMem& cat, int threads) {
	std::cout << "[D] Inventory (using RiftBag for items, RI::Inventory for stacks)\n";

	const uint32_t NINV = 20000;
	const uint32_t T = std::max(1, threads);

	// --- Components / Definitions Setup ---
	const std::string klass = "BladeWeapon";
	auto tSpecOpt = trip.get(klass);
	if (!tSpecOpt) { std::cerr << " triplets missing " << klass << "\n"; return; }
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
		std::cerr << " insufficient parts for class " << klass << "\n"; return;
	}

	// helpers for stacks/defs
	const RI::MatId MAT_BAR_IRON_T2 = RI::MatIdFromStr("BAR_IRON_T2");
	const RI::DefId DEF_HP = RI::DefIdFromStr("POTION_HP_SMALL");
	const RI::DefId DEF_BP_BLADE = RI::DefIdFromStr("BLUEPRINT_BLADEWEAPON_T2");

	// --- RiftBag Setup ---
	MockBagValidator validator;

	std::vector<std::unique_ptr<RI::Inventory>> invs;
	invs.reserve(NINV);

	std::vector<std::unique_ptr<RB::Bag>> bags;
	bags.reserve(NINV);


	double t_create = bench_seconds([&] {
		for (uint32_t i = 0; i < NINV; i++) {
			invs.emplace_back(std::make_unique<RI::Inventory>(&trip, &cat, &compEng));
			bags.emplace_back(std::make_unique<RB::Bag>(RB::Model{}, &validator));
		}
		});
	std::cout << " [D1] create: " << t_create << " s | invs/sec=" << (double)NINV / t_create << "\n";


	// --- Seed Stacks/Parts ---
	double t_seed = bench_seconds([&] {
		for (uint32_t i = 0; i < NINV; i++) {
			auto& inv = *invs[i];

			// Stacked items (managed by RI::Inventory)
			inv.addMaterial(MAT_BAR_IRON_T2, 200);
			inv.addConsumable(DEF_HP, 20);

			// Equipment (managed by RB::Bag)
			const RB::DefId PART_DEF_ID = corePool[i % corePool.size()];

			// Add a simple item instance to the grid
			bags[i]->addToGrid(PART_DEF_ID, "{\"source\":\"seed\"}");
		}
		});
	std::cout << " [D2] seed stacks/parts/bag items: " << t_seed << " s\n";


	// --- Equip/Unequip Ops ---
	std::atomic<uint64_t> equipped_success{ 0 }, unequipped_success{ 0 };
	double t_ops = bench_seconds([&] {
		std::vector<std::thread> pool; pool.reserve(T);
		for (uint32_t t = 0; t < T; t++) {
			pool.emplace_back([&, t] {
				for (uint32_t i = t; i < NINV; i += T) {
					auto& bag = *bags[i];
					auto& inv = *invs[i];

					// 1. Find the first item in the grid (which we seeded)
					RB::ItemId itemToEquip = 0;
					const auto& model = bag.view();
					if (!model.grid.empty() && model.grid[0]) {
						itemToEquip = model.grid[0]->iid;
					}

					if (itemToEquip) {
						// 2. Equip the item to the Chest slot (Armor)
						auto res = bag.equipArmor(RB::Armor::Chest, itemToEquip, 120);
						if (res.delta) equipped_success++;

						// 3. Occasionally unequip it back to the grid
						if ((i & 7) == 0) {
							auto res2 = bag.unequipArmor(RB::Armor::Chest);
							if (res2) unequipped_success++;
						}
					}

					// Basic stack ops (still run on RI::Inventory)
					RI::Delta d;
					inv.useConsumable(DEF_HP, 1, &d);
				}
				});
		}
		for (auto& th : pool) th.join();
		});
	std::cout << " [D3] bag ops: " << t_ops << " s | equipped=" << equipped_success.load()
		<< " unequipped=" << unequipped_success.load() << "\n";


	// --- JSON serialize/deserialize (Uses RI::Inventory's JSON functions) ---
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
	std::cout << " [D4] serialize: " << t_ser << " s | invs/sec=" << (double)NINV / t_ser
		<< " | total=" << std::fixed << std::setprecision(2) << (double(bytes_total) / (1024.0 * 1024.0)) << " MiB\n";
	std::cout << " [D5] deserialize: " << t_des << " s | invs/sec=" << (double)NINV / t_des << "\n";
}


// =======================================================
// G. MAIN
// =======================================================
int main(int argc, char** argv) {
	Args args = parseArgs(argc, argv);
	std::cout << "RiftInventory_Bench — core pipeline isolated (Particles->Elements->Components->Inventory/Bag)\n";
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
		std::cout << " [sanity] Elements.FUSION: " << (st == RE::Status::OK ? "OK" : "FAIL") << "\n";
	}

	// ---- Components ----
	CatMem cat; TripMem trip;
	bool okParts = LoadPartsJSON(cat, args.partsPath);
	bool okTrips = LoadTripletsJSON(trip, args.tripPath);
	if (!okParts || !okTrips) { std::cout << " [components] JSON missing; seeding minimal\n"; SeedComponentsMinimal(cat, trip); }
	RC::Engine compEng(&trip, &cat);
	std::cout << "[C] Components: parts=" << cat.map.size() << " classes=" << trip.map.size() << "\n";

	// ---- Inventory (new API) ----
	InventoryPhase(compEng, trip, cat, args.threads);

	return 0;
}