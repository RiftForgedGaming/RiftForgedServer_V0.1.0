// RiftSyncServer.cpp — RF::RiftState + RWire + RFPhys + Abilities + TerrainService RAW32 tiling
    // Build: VS2022 (/std:c++20). Single TU, no PCH.

    #define NOMINMAX
    #define _CRT_SECURE_NO_WARNINGS

    // ===================== toggles =====================
    #define DEV_SINGLE_CLIENT_FALLBACK 1
    #define LOG_UNKNOWN_RAW_ONCE       1
    #define DISABLE_SELF_CHECK         0
    #define RF_FAST_INPUT_DECODE       1
    #define RF_INPUT_DEBUG             0

    // ---- Physics/Net toggles ----
    #define RF_PHYS_SLEEP_ENABLE            1   // let dynamics sleep when idle
    #define RF_PHYS_FILTER_DYN_DYN          0   // 0 = collide with everything (dyn-dyn ON)
    #define RF_PHYS_SOLVER_TWEAKS           1   // cheaper solver/dispatcher defaults
    #define RF_PHYS_ENABLE_CCD_FOR_CAPSULES 0   // 0: off for capsules unless you really need it


#include <random>
    #include <sstream>
    #include <cstdio>
    #include <atomic>
    #include <cassert>
    #include <chrono>
    #include <cmath>
    #include <cstdint>
    #include <cstdlib>
    #include <cstring>
    #include <functional>
    #include <iostream>
    #include <memory>
    #include <mutex>
    #include <string>
    #include <thread>
    #include <unordered_set>
    #include <unordered_map>
    #include <vector>
    #include <algorithm>
    #include <filesystem>
    #include <fstream>
    #include <regex>
    #include <condition_variable>
    #include <deque>
    #include <sodium.h>
    #include "DB.hpp"
#include <nlohmann/json.hpp>
    // === feature toggles for incremental split ===
#define RFS_USE_SHARDWORLD 1   // 0 = keep current world code; 1 = use ShardWorld surface
#include "include/RiftSyncServer.hpp"
#include "include/RiftShard/RiftShard.hpp"
#include "include/RiftShard/ShardWorld.hpp"
#include "include/RiftCombat/RiftCombat.hpp"

using namespace rshard;

    #include "src/terrain/TerrainService/TerrainService.hpp"

    // 1) Messages
    #include "src/core/c2s_messages/c2s_messages.hpp"
    #include "src/core/s2c_messages/s2c_messages.hpp"
    #include "src/core/common_types/common_types.hpp"

    // 2) Endian primitives
    #include "src/core/serialization/rfh_wire_endian_and_serializers.hpp"

    // 3) Wire core (Header/Kind + kVersion + PackHeader + template Unpack)
    #include "src/core/serialization/rfh_wire_core.hpp"

    // 4) C2S body-unpack shims so Dispatch can ADL-find them
    #include "src/core/serialization/server_c2s_unpack_shims.hpp"

    // 5) Your body packers (member/free Pack for each message)
    #include "include/RiftHandler/rfh_serializer.hpp"

    // 6) Our S2C header+body pack shim
    #include "src/core/serialization/server_s2c_pack_shims.hpp"

    // 6.5) Canonical forwarder: RiftHandler::Pack(out,msg) -> Wire::Pack(out,msg)
    #include "src/core/serialization/rfh_pack_bridge.hpp"

    // 7) Finally, the dispatcher
    #include "include/net/Wire_Dispatch_Server.hpp"

    // === Rift core ===
    #include "RiftTime.hpp"
    #include "include/RiftState/RiftState.hpp"         // RF::RiftState API (uses your Entity.hpp internally)
    #include "include/RiftHandler/rfh_public.hpp"      // EntityView + encode_s2c_snapshot

    // --- AI / API ---
    #include "include/RiftAPI/Types.hpp"
    #include "include/RiftAPI/Adapter.hpp"
    #include "include/RiftAPI/RiftAPI.hpp"
    #include "include/RiftAI/RiftAI.hpp"
    #include "include/RiftCommands/Parser.hpp" 
    #include "RiftEventBus.hpp"
#include "include/RiftInventory/RiftInventory.hpp"
#include "include/RiftParticles/RiftParticles.hpp"
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftCrafting/RiftCrafting.hpp"
#include "include/RiftElements/RiftElements.hpp"
#include "include/RiftBag/RiftBag.hpp"

    // === Optional self-check ===
    #include "src/core/Server/RiftSelfCheck/RiftSelfCheck.hpp"
    #if DISABLE_SELF_CHECK
    #  undef  RFS_HAS_SELF_CHECK
    #  define RFS_HAS_SELF_CHECK 0
    #else
    #  if __has_include("RiftSelfCheck.hpp")
    #    include "RiftSelfCheck.hpp"
    #    define RFS_HAS_SELF_CHECK 1
    #  else
    #    define RFS_HAS_SELF_CHECK 0
    #  endif
    #endif
// ==== Camera-facing action mode ====
#define RF_CAM_FACE_MOUSE 1   // 1 = face mouse/camera (ARPG), 0 = legacy TurnIntent/QE yaw
#define RF_YAW_SMOOTH     1   // 1 = smooth turn-to-aim, 0 = instant snap

// ---- Monster Registry (minimal) ---------------------------------
struct MonsterDef {
    std::string id, name;
    std::string archetype;            // Normal/Elite/etc
    std::string species;              // Beastkin/...
    struct { std::string kind; std::vector<std::string> elem; } type;
    uint16_t lvlMin = 1, lvlMax = 1;
    std::string aiPreset;
    std::vector<std::string> abilities;
    // simple growth
    int hp_base = 0, hp_per_level = 0, will_base = 0, will_per_level = 0;

    // drops
    struct {
        std::unordered_map<std::string, std::pair<int, int>> particles; // tag -> [min,max]
        std::vector<std::pair<std::string, double>> elements;           // (triadId, chance)
    } drops;
};

struct MonsterRegistry {
    std::vector<MonsterDef> defs;   // includes bosses appended after
    const MonsterDef* findById(std::string_view id) const {
        for (auto& d : defs) if (d.id == id) return &d;
        return nullptr;
    }
};

// simple json alias (adjust if you use rapidjson)
#include <nlohmann/json.hpp>
using Json = nlohmann::json;

static MonsterRegistry g_monsters;

static bool load_monsters_from(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) { std::cerr << "[monsters] open fail: " << p << "\n"; return false; }
    Json j; f >> j;

    auto JtoDef = [&](const Json& jd, const Json& jdefaults)->MonsterDef {
        MonsterDef d{};
        d.id = jd.value("id", "");
        d.name = jd.value("name", d.id);
        d.archetype = jd.value("archetype", "Normal");
        d.species = jd.value("species", "Humanoids");
        // type
        if (auto* jt = jd.contains("type") ? &jd["type"] : nullptr) {
            d.type.kind = (*jt).value("kind", "Single");
            if (jt->contains("element")) for (auto& e : (*jt)["element"]) d.type.elem.push_back(e.get<std::string>());
        }
        // levels
        if (jd.contains("level_range") && jd["level_range"].is_array() && jd["level_range"].size() == 2) {
            d.lvlMin = (uint16_t)jd["level_range"][0].get<int>();
            d.lvlMax = (uint16_t)jd["level_range"][1].get<int>();
        }
        // ai
        if (jd.contains("ai")) d.aiPreset = jd["ai"].value("preset", "grunt");
        // abilities
        if (jd.contains("abilities")) for (auto& a : jd["abilities"]) d.abilities.push_back(a.get<std::string>());

        // stats (fallback to defaults)
        d.hp_base = jd.value("stats", Json::object()).value("hp_base", jdefaults.value("hp_base", 80));
        d.hp_per_level = jd.value("stats", Json::object()).value("hp_per_level", jdefaults.value("hp_per_level", 12));
        d.will_base = jd.value("stats", Json::object()).value("will_base", jdefaults.value("will_base", 0));
        d.will_per_level = jd.value("stats", Json::object()).value("will_per_level", jdefaults.value("will_per_level", 0));

        // drops
        if (jd.contains("drops")) {
            auto& dr = jd["drops"];
            if (dr.contains("particles")) {
                for (auto it = dr["particles"].begin(); it != dr["particles"].end(); ++it) {
                    const std::string k = it.key();
                    int mn = 1, mx = 1;
                    if (it.value().is_array() && it.value().size() == 2) {
                        mn = it.value()[0].get<int>();
                        mx = it.value()[1].get<int>();
                    }
                    d.drops.particles[k] = { mn,mx };
                }
            }
            if (dr.contains("elements")) {
                for (auto& e : dr["elements"]) {
                    if (e.is_array() && e.size() == 2) {
                        d.drops.elements.emplace_back(e[0].get<std::string>(), e[1].get<double>());
                    }
                }
            }
        }
        return d;
        };

    const Json jdefaults = j.value("defaults", Json::object());

    g_monsters.defs.clear();
    for (auto& jd : j["defs"])   g_monsters.defs.push_back(JtoDef(jd, jdefaults));
    if (j.contains("bosses")) for (auto& jb : j["bosses"]) g_monsters.defs.push_back(JtoDef(jb, jdefaults));

    std::cout << "[monsters] loaded " << g_monsters.defs.size() << " defs\n";
    return true;
}

// trivial helpers for spawn & scaling
static int monster_hp_at(const MonsterDef& d, int L) {
    L = std::clamp(L, (int)d.lvlMin, (int)d.lvlMax);
    return d.hp_base + (L - d.lvlMin) * d.hp_per_level;
}

// Pick a monster def for a target level with optional filters.
// Returns the first in-range match that satisfies filters,
// else the first higher-level def as fallback, else the first def.
static const MonsterDef* pick_monster_for_level(
    int level,
    std::string_view archetypeFilter = {},
    std::string_view requireSpecies = {}
) {
    if (g_monsters.defs.empty()) return nullptr;
    const int L = std::max(level, 1);

    const MonsterDef* higherFallback = nullptr;

    for (const auto& m : g_monsters.defs) {
        // exact range match
        if (m.lvlMin <= L && L <= m.lvlMax) {
            if (!archetypeFilter.empty() && m.archetype != archetypeFilter) continue;
            if (!requireSpecies.empty() && m.species != requireSpecies)  continue;
            return &m;
        }
        // remember first higher-level for fallback if nothing matches exactly
        if (!higherFallback && m.lvlMin > L) higherFallback = &m;
    }

    if (higherFallback) return higherFallback;
    return &g_monsters.defs.front();
}

// Roll result for drop tables
struct DropRoll {
    std::unordered_map<std::string, int> particles; // particle tag -> quantity
    std::vector<std::string>             elements;  // awarded element triad IDs
};

// Core drop roller using a provided RNG (deterministic if you seed it).
static DropRoll roll_drops_rng(const MonsterDef& md, std::mt19937_64& rng) {
    DropRoll out;

    // particles: map<string, [min,max]>
    for (const auto& kv : md.drops.particles) {
        const std::string& tag = kv.first;
        int lo = kv.second.first;
        int hi = kv.second.second;
        if (hi < lo) std::swap(lo, hi);
        if (hi <= 0) continue;

        std::uniform_int_distribution<int> qty(lo, hi);
        const int q = qty(rng);
        if (q > 0) out.particles[tag] += q;
    }

    // elements: vector of (triadId, probability)
    for (const auto& pair : md.drops.elements) {
        const std::string& triadId = pair.first;
        const double       p = pair.second;
        if (p <= 0.0) continue;
        if (p >= 1.0) { out.elements.push_back(triadId); continue; }
        std::bernoulli_distribution hit(p);
        if (hit(rng)) out.elements.push_back(triadId);
    }

    return out;
}

// Convenience wrapper: thread-local RNG (good default for server-side randomness)
static DropRoll roll_drops(const MonsterDef& md) {
    static thread_local std::mt19937_64 rng{ std::random_device{}() };
    return roll_drops_rng(md, rng);
}

// Spawn one monster from a MonsterDef, with level override.
// You provide: where to spawn, how to register AI, and how to attach physics.
static void spawn_monster_from_def(
    RF::RiftState& state,
    rshard::ShardWorld& /*world*/, // kept for symmetry/future use
    const MonsterDef& md,
    int level,
    const RF::Transform& where,
    std::vector<RF::EntityID>& outIds,
    const std::function<void(RF::EntityID, const std::string&)>& register_ai,
    const std::function<void(RF::EntityID, const RF::Transform&)>& spawn_physics
) {
    RF::MonsterCreateParams mp{};
    mp.archetype_id = RF::EntityFlags{ 1 }; // keep your flagging scheme for now
    mp.level = (uint16_t)std::clamp(level, (int)md.lvlMin, (int)md.lvlMax);
    mp.initial_transform = where;

    RF::EntityID id = state.create_monster(mp);
    outIds.push_back(id);

    if (spawn_physics)  spawn_physics(id, where);
    if (register_ai)    register_ai(id, md.aiPreset);

    // (Optional) You can stash MonsterDef metadata onto components here if needed.
    // e.g., state.set_monster_profile(id, md.id.c_str(), md.archetype.c_str(), md.species.c_str(), ...);
}

// Angle helpers
static inline float rf_wrapPI(float a) {
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}
// Your basis is (-sin(yaw), +cos(yaw)) → yaw = atan2(-fx, fy)
static inline float rf_yaw_from_forward2D(float fx, float fy) {
    return std::atan2(-fx, fy);
}
// Critically-damped step toward target yaw
static inline float rf_smooth_damp_yaw(float cur, float target, float lambda, float dt) {
    const float err = rf_wrapPI(target - cur);
    const float k = 1.0f - std::exp(-lambda * dt);   // 0..1
    return rf_wrapPI(cur + k * err);
}
    // === Transport (RiftNet C-API) ===
    #include "include/RiftNet/RiftServer.hpp"
    #include "include/riftnet/RiftCommon.hpp"

    // === Timer resolution helper (Windows) ===
    #include "utilities/TimerResolution/TimerResolution.hpp"

    // === Logger ===
    #include "utilities/logger/Logger.hpp"

    // === Physics ===
    #include "include/RiftPhys/RiftPhysAPI.hpp"
    #include <btBulletDynamicsCommon.h>
    #include <BulletCollision/CollisionShapes/btCapsuleShape.h> // explicit for capsule Z

    // === Abilities ===
    #include "include/RiftAbilities/RiftAbilities.hpp"
    //#include "include/RiftAbilities/AbilityIDs.hpp"
//#include "include/RFDataBridge/RFDataBridge.hpp"

// Simple global tag index used by tag* ops
static std::unordered_map<std::string, std::vector<RF::EntityID>> s_tagIdx;

// Physics hooks the API can call (no TileSim types here)
struct PhysicsHooks {
    std::function<void(RF::EntityID, const RiftAPI::Vec3&, float /*yaw*/)> teleport_set;
    std::function<void(RF::EntityID, const RiftAPI::Vec3&)>                set_desired_vel;
    std::function<void(RF::EntityID)>                                      wake_body;
    std::function<bool(const RiftAPI::Vec3&, const RiftAPI::Vec3&)>        los_ray_world;
    std::function<void(RF::EntityID, const RiftAPI::Vec3&)>                fire_hitscan;

};

// Forward declare the factory (definition will be below)
static RiftAPI::API MakeLocalAPI(RF::RiftState& state, const PhysicsHooks& hooks) {
    using RiftAPI::Vec3; using RiftAPI::Nearby;
    RiftAPI::Adapter A{};

    // Keep stable references after this function returns
    RF::RiftState* st = &state;         // pointer to the real state_
    PhysicsHooks   hk = hooks;          // copy the functors

    A.getTransform = [st](RF::EntityID id) -> const RF::Transform& {
        static thread_local RF::Transform tb[2]; static thread_local int i = 0; i ^= 1;
        RF::Transform& out = tb[i];
        if (!st->get_transform(id, out)) { static RF::Transform zero{}; return zero; }
        return out;
        };
    A.getTeam = [](RF::EntityID) { return uint16_t(0); };
    A.isAlive = [st](RF::EntityID id) { return st->is_alive(id); };

    A.querySphere = [st](const Vec3& c, float r, uint16_t /*mask*/, std::vector<Nearby>& out) {
        out.clear(); const float r2 = r * r;
        st->for_each_entity([&](RF::EntityID id) {
            RF::Transform t{}; if (!st->get_transform(id, t)) return;
            const float dx = t.px - c.x, dy = t.py - c.y, dz = t.pz - c.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= r2) out.push_back({ id, d2 });
            });
        std::sort(out.begin(), out.end(), [](const Nearby& a, const Nearby& b) { return a.distSq < b.distSq; });
        };

    A.spawn = [st](const RiftAPI::SpawnParams& p) {
        RF::MonsterCreateParams mp{}; mp.archetype_id = p.archetype; mp.level = 1; mp.initial_transform = p.xform;
        return st->create_monster(mp);
        };
    A.despawn = [st](RF::EntityID id) { if (!st->is_alive(id)) return false; st->destroy_entity(id); return true; };

    A.teleport = [hk](RF::EntityID id, const Vec3& p, float yaw) { if (hk.teleport_set) hk.teleport_set(id, p, yaw); };
    A.setDesiredVelocity = [hk](RF::EntityID id, const Vec3& v) { if (hk.set_desired_vel) hk.set_desired_vel(id, v); };
    A.faceYaw = [st, hk](RF::EntityID id, float yaw) {
        if (hk.wake_body) hk.wake_body(id);
        RF::Transform t{}; if (st->get_transform(id, t)) { t.yaw = yaw; st->set_transform(id, t); }
        };

    A.applyDamage = [st](RF::EntityID tgt, RF::EntityID src, int amt) { st->apply_damage(tgt, src, amt); };

    // simple tags stay as they were (no external captures)
    A.tagAdd = [](const char* tag, RF::EntityID id) { if (tag && *tag) s_tagIdx[tag].push_back(id); };
    A.tagRemove = [](const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return; auto it = s_tagIdx.find(tag); if (it == s_tagIdx.end()) return;
        auto& v = it->second; v.erase(std::remove(v.begin(), v.end(), id), v.end()); if (v.empty()) s_tagIdx.erase(it);
        };
    A.tagCollect = [](const char* tag, std::vector<RF::EntityID>& out) {
        out.clear(); if (!tag || !*tag) return; auto it = s_tagIdx.find(tag); if (it != s_tagIdx.end()) out = it->second;
        };

    A.losRay = [hk](const Vec3& a, const Vec3& b) { return hk.los_ray_world ? hk.los_ray_world(a, b) : true; };
    A.findPath = [](const Vec3& a, const Vec3& b, std::vector<Vec3>& out) { out = { a,b }; return true; };
    A.projectToNav = [](const Vec3& p) { return p; };
    A.fireRay = hooks.fire_hitscan;

    return RiftAPI::API(std::move(A));
}

    // === Ascension Tree ===
    // === Ascension-progress (internal, alpha) ===
    // Minimal internal state so we can level RL/CL and rank nodes without depending on RF::Ascension headers yet.
    struct AscNodeState { uint16_t rank = 0; };

    struct AscCharState {
        uint16_t rl = 1;      // Resonance Level
        uint32_t rx = 0;      // Resonance XP (current)
        uint16_t cl = 1;      // Class Level
        uint32_t cx = 0;      // Class XP (current)
        std::unordered_map<uint32_t, AscNodeState> nodes; // nodeId -> rank
    };

    // CharacterId (uint64_t) -> progression
    // (We’ll swap this to RF::Ascension service when you plug the real DS.)
    struct AscensionService {
        std::unordered_map<uint64_t, AscCharState> chars;
        AscCharState& ofChar(uint64_t cid) { return chars[cid]; }
    };


    namespace RH = ::RiftHandler;
    namespace C2S = ::RiftHandler::C2S;
    namespace S2C = ::RiftHandler::S2C;
    namespace Shared = ::RiftHandler::Shared;
    namespace RWire = ::RiftHandler::Wire;
    namespace RAPI = ::RiftAPI;
    namespace RI = ::RiftInventory;

    
    // If you have the enum value in RWire::Kind::S2C_ProgressHUD,
    // lock it to the literal your client uses (0x2810).
    static_assert((uint16_t)RWire::Kind::S2C_ProgressHUD == 0x2810, "S2C_ProgressHUD kind must be 0x2810");

    static inline bool rf_test_flag(uint8_t v, uint8_t bit) { return (v & bit) != 0; }
    enum : uint8_t { MF_SPRINT = 0x01 };

    // ===== Version gate (launcher + client) =====
    namespace Version {
        // Bump when you make an incompatible wire change
        constexpr uint16_t PROTOCOL = 2;

        // Minimum launcher and game client build numbers that are allowed
        constexpr uint32_t MIN_LAUNCHER_BUILD = 1005;
        constexpr uint32_t MIN_CLIENT_BUILD = 1021;

        // Optional allowlist (rolling builds you permit)
        constexpr uint32_t ALLOW_BUILDS[] = { 1021, 1022 };
        inline bool build_allowed(uint32_t b) {
            for (uint32_t x : ALLOW_BUILDS) if (x == b) return true;
            return false;
        }
    }

    // A tiny ClientHello body layout (LE):
    // u16 proto, u16 caps, u32 clientBuild, u32 launcherBuild
    struct ClientHelloBody {
        uint16_t proto;
        uint16_t caps;
        uint32_t clientBuild;
        uint32_t launcherBuild;
    };

    // ===================== Config =====================
    namespace RFK {
        static constexpr uint32_t DT_US = 5555;       // ~200 Hz outer tick, set to 6666 for 150zh
        static constexpr uint32_t ENTS = 0;
        static constexpr uint32_t LOG_WINDOW_TICKS = 200;

        // Network snapshot cadence (effective now)
        static constexpr uint32_t SNAPSHOT_HZ = 30;   // try 30 if you want even more headroom
        static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

        static constexpr float    TOPDOWN_PLANE_Y = 0.f; // Z-up
        static constexpr float    INPUT_SPEED = 6.0f;   // was 4.0f
        static constexpr float    SPRINT_MULT = 1.6f;   // Shift → ~9.6 m/s
        static constexpr float    SPRINT_YAW_SCALE = 1.0f; // keep yaw same (set <1 to damp)

        static constexpr uint16_t LISTEN_PORT = 10101;
		static constexpr uint16_t LISTEN_PORT_ALT = 10102; // alternate port for dev
		static constexpr uint16_t LISTEN_PORT_PTR = 10103; // alternate port for PTR
        static constexpr size_t   MAX_CLIENTS = 500;

        static constexpr bool     DEMO_AUTOPILOT = false;

        // Physics fixed-step (60 Hz)
        static constexpr double   PHYS_HZ = 60.0;
        static constexpr uint64_t PHYS_STEP_US = (uint64_t)(1'000'000.0 / PHYS_HZ + 0.5);
        static constexpr int      PHYS_MAX_CATCHUP = 4; // safety clamp

        // AOI — **strictly 150 m radius around players**
        static constexpr float    AOI_CELL_M = 192.0f;   // grid size
        static constexpr float    AOI_RADIUS_M = 80.0f; // hard cap radius
        static constexpr uint32_t AOI_MAX_ENTS = 80;   // cap per snapshot
    }

    // ===================== Perf/Budget =====================
    namespace Perf {
        using steady = std::chrono::steady_clock;
        static inline steady::time_point now() { return steady::now(); }
        static inline uint64_t ns(steady::duration d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }
        struct ScopeTimer { steady::time_point t0{ now() }; uint64_t elapsed_ns() const { return ns(steady::now() - t0); } };
        struct BudgetMeter {
            const char* name; uint64_t ns_budget; int tripN; int overN{ 0 }; bool tripped{ false };
            uint64_t acc_ns{ 0 }; std::vector<uint32_t> samples_ns;
            void begin_window(size_t expect) { samples_ns.clear(); samples_ns.reserve(expect); acc_ns = 0; overN = 0; tripped = false; }
            void sample(uint64_t ns) { acc_ns += ns; samples_ns.push_back((uint32_t)std::min<uint64_t>(ns, UINT32_MAX)); if (ns > ns_budget) { if (++overN >= tripN) { tripped = true; overN = 0; } } }
            double avg_ms() const { const size_t n = samples_ns.size(); return n ? (double(acc_ns) / 1e6) / double(n) : 0.0; }
            double pct_ms(double p) const {
                if (samples_ns.empty()) return 0.0; std::vector<uint32_t> tmp = samples_ns;
                const size_t k = (size_t)std::clamp(std::ceil(p * (tmp.size() - 1)), 0.0, double(tmp.size() - 1));
                std::nth_element(tmp.begin(), tmp.begin() + k, tmp.end()); return double(tmp[k]) / 1e6;
            }
        };
        struct Budgets {
            BudgetMeter pump{ "pump",      300'000, 8 };
            BudgetMeter dispatch{ "dispatch",600'000,8 };
            BudgetMeter phys{ "phys",    1'200'000,8 };
            BudgetMeter snap{ "snapshot",  700'000,8 };
            BudgetMeter send{ "send",      400'000,8 };
            bool degrade_compression{ false }, degrade_interest{ false };
            void begin_window(size_t expect) { pump.begin_window(expect); dispatch.begin_window(expect); phys.begin_window(expect); snap.begin_window(expect); send.begin_window(expect); degrade_compression = degrade_interest = false; }
            void end_window_apply() { degrade_compression = degrade_compression || snap.tripped || send.tripped; degrade_interest = degrade_interest || phys.tripped || dispatch.tripped; }
        };
    }

    // =============== RF::EntityID helpers =================
    static inline uint32_t eid_u32(RF::EntityID id) noexcept { return id.v; }
    static inline RF::EntityID eid_from_u32(uint32_t v) noexcept { RF::EntityID id{}; id.v = v; return id; }
    // ---- Network projectile tagging (server -> client top-bit), file-scope ----
    namespace RFNet {
        static constexpr uint32_t kNetProjectileBit = 0x80000000u;

        // Which ECS entities should be sent as "projectiles" on the wire
        static std::unordered_set<uint32_t> g_proj_tag;  // key = eid_u32(entity)

        inline void tag_projectile(RF::EntityID e) { g_proj_tag.insert(eid_u32(e)); }
        inline void untag_projectile(RF::EntityID e) { g_proj_tag.erase(eid_u32(e)); }

        inline bool is_projectile(RF::EntityID e) { return g_proj_tag.count(eid_u32(e)) != 0; }

        inline uint32_t to_net_id(RF::EntityID e) {
            const uint32_t u = eid_u32(e);
            return g_proj_tag.count(u) ? (u | kNetProjectileBit) : u;
        }
    }


    // ============== Snapshot frame ==============
    struct SnapshotStatsLite { uint32_t frame_bytes{ 0 }; };

    static bool build_full_snapshot_frame(RF::RiftState& s,
        uint64_t /*tick*/, uint64_t /*last_tick_unused*/,
        std::vector<uint8_t>& out_frame,
        SnapshotStatsLite* stats)
    {
        using RiftHandler::EntityView;

        std::vector<EntityView> views; views.reserve(256);
        s.for_each_entity([&](RF::EntityID id) {
            RF::Transform t{}; if (!s.get_transform(id, t)) return;

            uint8_t hp8 = 0, will8 = 0;
            if (RF::StatsComponent sc{}; s.get_stats(id, sc)) {
                const int hp = std::clamp(sc.health, 0, 255);
                const int will = std::clamp(sc.will, 0, 255);
                hp8 = static_cast<uint8_t>(hp);
                will8 = static_cast<uint8_t>(will);
            }
            RiftHandler::EntityView v{};
            const bool isProj = RFNet::is_projectile(id);
            v.id = RFNet::to_net_id(id);                 // top-bit for projectiles
            v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;

            if (isProj) {
                v.anim_state = 0;                         // no bars on slugs
            }
            else {
                v.anim_state = (uint16_t(hp8) << 8) | uint16_t(will8);
            }


            views.push_back(v);
            });
        std::sort(views.begin(), views.end(), [](const auto& a, const auto& b) { return a.id < b.id; });

        RiftHandler::S2C_Snapshot_Header hdr{ 0u, 0u, (uint16_t)views.size() };
        std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
        uint32_t pay_len = 0;
        auto st = RiftHandler::encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
            payload.data(), (uint32_t)payload.size(), &pay_len);
        if (st != RiftHandler::Status::OK) return false;

        out_frame.clear(); out_frame.reserve(8 + pay_len);
        RWire::Header hh{
            static_cast<uint16_t>(RWire::Kind::S2C_Snapshot),
            RWire::kVersion,
            static_cast<uint32_t>(pay_len)
        };
        RWire::PackHeader(out_frame, hh);
        out_frame.insert(out_frame.end(), payload.data(), payload.data() + pay_len);

        if (stats) stats->frame_bytes = (uint32_t)out_frame.size();
        return true;
    }

    static bool build_snapshot_for_ids(RF::RiftState& s,
        const std::vector<RF::EntityID>& include_ids,
        std::vector<uint8_t>& out_frame,
        SnapshotStatsLite* stats)
    {
        using RiftHandler::EntityView;
        std::vector<EntityView> views; views.reserve(include_ids.size());

        for (auto eid : include_ids) {
            RF::Transform t{}; if (!s.get_transform(eid, t)) continue;

            uint8_t hp8 = 0, will8 = 0;
            if (RF::StatsComponent sc{}; s.get_stats(eid, sc)) {
                hp8 = (uint8_t)std::clamp(sc.health, 0, 255);
                will8 = (uint8_t)std::clamp(sc.will, 0, 255);
            }
            RiftHandler::EntityView v{};
            const bool isProj = RFNet::is_projectile(eid);
            v.id = RFNet::to_net_id(eid);
            v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;

            if (isProj) {
                v.anim_state = 0;
            }
            else {
                v.anim_state = (uint16_t(hp8) << 8) | uint16_t(will8);
            }

            views.push_back(v);
        }
        std::sort(views.begin(), views.end(), [](const auto& a, const auto& b) { return a.id < b.id; });

        RiftHandler::S2C_Snapshot_Header hdr{ 0u, 0u, (uint16_t)views.size() };
        std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
        uint32_t pay_len = 0;
        auto st = RiftHandler::encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
            payload.data(), (uint32_t)payload.size(), &pay_len);
        if (st != RiftHandler::Status::OK) return false;

        out_frame.clear(); out_frame.reserve(8 + pay_len);
        RWire::Header hh{ (uint16_t)RWire::Kind::S2C_Snapshot, RWire::kVersion, (uint32_t)pay_len };
        RWire::PackHeader(out_frame, hh);
        out_frame.insert(out_frame.end(), payload.data(), payload.data() + pay_len);

        if (stats) stats->frame_bytes = (uint32_t)out_frame.size();
        return true;
    }

    static inline S2C::QPos3 MetersToQPos3(float x, float y, float z) {
        auto q = [](float m) -> int32_t { return (int32_t)std::llround(m * 100.0f); };
        return S2C::QPos3{ q(x), q(y), q(z) };
    }

    // ===================== RiftNet transport =====================
    class RiftNetTransport {
    public:
        using ConnId = uint32_t;
        RiftNetTransport() = default;
        ~RiftNetTransport() {
            // Stop TX thread first (it may be waiting on cv)
            tx_thread_.request_stop();
            { std::lock_guard<std::mutex> lk(tx_mtx_); }
            tx_cv_.notify_all();
            if (server_) { rift_server_stop(server_); rift_server_destroy(server_); }
        }

        bool init(uint16_t listen_port) {
            const char* bind_addrs[] = { "0.0.0.0" };
            for (const char* addr : bind_addrs) {
                uint16_t port = listen_port;
                for (int attempt = 0; attempt < 16; ++attempt) {
                    RiftServerConfig cfg{}; cfg.host_address = addr; cfg.port = port;
                    cfg.event_callback = &RiftNetTransport::on_event_trampoline; cfg.user_data = this;
                    server_ = rift_server_create(&cfg);
                    if (!server_) { std::cerr << "RiftNet: rift_server_create failed for " << addr << ":" << port << "\n"; return false; }
                    const RiftResult rr = rift_server_start(server_);
                    if (rr == RIFT_SUCCESS) {
                        std::cout << "RiftNet: listening on " << addr << ":" << port << "\n";
                        tx_thread_ = std::jthread([this](std::stop_token st) { tx_loop(st); });
                        return true;
                    }
                    std::cerr << "RiftNet: start failed (code=" << (int)rr << ") on " << addr << ":" << port << ", retrying...\n";
                    rift_server_destroy(server_); server_ = nullptr; ++port;
                }
            }
            std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
            return false;
        }

        struct Packet { ConnId conn; bool resolved; std::vector<uint8_t> bytes; };
        struct ConnEvent { enum Type { Connect, Disconnect } type; ConnId conn; };

        void drain_packets(std::vector<Packet>& out) { std::lock_guard<std::mutex> lk(inbox_mtx_); out.swap(inbox_); }
        void drain_conn_events(std::vector<ConnEvent>& o) { std::lock_guard<std::mutex> lk(conn_mtx_);  o.swap(conn_events_); }

        void send_to(ConnId conn, const void* data, uint32_t size) {
            if (!server_ || !data || size == 0) return;
            RiftClientId raw{};
            {
                std::lock_guard<std::mutex> lk(map_mtx_);
                auto it = conn2raw_.find(conn);
                if (it == conn2raw_.end()) return;
                raw = it->second;
            }
            rift_server_send(server_, raw, static_cast<const uint8_t*>(data), size);
        }

        // ---- AOI snapshot paths ----
        void get_active_conns(std::vector<ConnId>& out) {
            std::lock_guard<std::mutex> lk(conn_mtx_);
            out.assign(conns_active_.begin(), conns_active_.end());
        }

        void send_snapshot_broadcast(const std::vector<uint8_t>& frame) {
            if (!server_ || frame.empty()) return;
            {
                std::lock_guard<std::mutex> lk(tx_mtx_);
                while (txq_.size() >= 2) txq_.pop_front();
                txq_.push_back(TxItem::Broadcast(frame));
            }
            tx_cv_.notify_one();
        }

        void send_snapshot_to(ConnId conn, const std::vector<uint8_t>& frame) {
            if (!server_ || frame.empty() || conn == 0) return;
            {
                std::lock_guard<std::mutex> lk(tx_mtx_);
                while (txq_.size() >= 4) txq_.pop_front(); // small lossy queue
                txq_.push_back(TxItem::Unicast(conn, frame));
            }
            tx_cv_.notify_one();
        }

        size_t frames_sent() const { return frames_sent_; }
        size_t bytes_sent()  const { return bytes_sent_; }

    private:
        struct TxItem {
            enum class Type { Broadcast, Unicast } type;
            ConnId conn{ 0 };
            std::vector<uint8_t> frame;
            static TxItem Broadcast(const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Broadcast; i.frame = f; return i; }
            static TxItem Unicast(ConnId c, const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Unicast; i.conn = c; i.frame = f; return i; }
        };
        std::deque<TxItem> txq_;

        void tx_loop(std::stop_token st) {
            for (;;) {
                TxItem item;
                {
                    std::unique_lock<std::mutex> lk(tx_mtx_);
                    tx_cv_.wait(lk, [&] { return !txq_.empty() || st.stop_requested(); });
                    if (st.stop_requested() && txq_.empty()) break;
                    item = std::move(txq_.front());
                    txq_.pop_front();
                }
                if (!server_ || item.frame.empty()) continue;

                if (item.type == TxItem::Type::Broadcast) {
                    rift_server_broadcast(server_, item.frame.data(), (uint32_t)item.frame.size());
                    std::lock_guard<std::mutex> lock(conn_mtx_);
                    frames_sent_ += conns_active_.size();
                    bytes_sent_ += item.frame.size() * conns_active_.size();
                }
                else {
                    RiftClientId raw{};
                    {
                        std::lock_guard<std::mutex> lk(map_mtx_);
                        auto it = conn2raw_.find(item.conn);
                        if (it == conn2raw_.end()) continue;
                        raw = it->second;
                    }
                    rift_server_send(server_, raw, item.frame.data(), (uint32_t)item.frame.size());
                    frames_sent_ += 1;
                    bytes_sent_ += item.frame.size();
                }
            }
        }

        static void on_event_trampoline(const RiftEvent* ev, void* user) {
            auto* self = static_cast<RiftNetTransport*>(user); if (!self || !ev) return; self->on_event(ev);
        }

        ConnId stable_from_raw(RiftClientId raw, bool& resolved) {
            std::lock_guard<std::mutex> lk(map_mtx_);
            auto it = raw2conn_.find(raw);
            if (it != raw2conn_.end()) { resolved = true; return it->second; }
    #if DEV_SINGLE_CLIENT_FALLBACK
            if (conns_active_.size() == 1) { resolved = false; return *conns_active_.begin(); }
    #endif
            resolved = false; return 0;
        }

        void on_event(const RiftEvent* ev) {
            switch (ev->type) {
            case RIFT_EVENT_CLIENT_CONNECTED: {
                const RiftClientId raw = ev->data.client_id;
                ConnId cid;
                {
                    std::lock_guard<std::mutex> lk(map_mtx_);
                    cid = ++next_conn_id_;
                    raw2conn_[raw] = cid;
                    conn2raw_[cid] = raw;
                }
                {
                    std::lock_guard<std::mutex> lk2(conn_mtx_);
                    conns_active_.insert(cid);
                    conn_events_.push_back(ConnEvent{ ConnEvent::Connect, cid });
                }
                std::cout << "[net] client+1 (conn=" << cid << ")\n";
                break;
            }
            case RIFT_EVENT_CLIENT_DISCONNECTED: {
                const RiftClientId raw = ev->data.client_id;
                ConnId cid = 0;
                {
                    std::lock_guard<std::mutex> lk(map_mtx_);
                    auto it = raw2conn_.find(raw);
                    if (it != raw2conn_.end()) { cid = it->second; raw2conn_.erase(it); conn2raw_.erase(cid); }
                }
                {
                    std::lock_guard<std::mutex> lk2(conn_mtx_);
                    if (cid) conns_active_.erase(cid);
                    conn_events_.push_back(ConnEvent{ ConnEvent::Disconnect, cid });
                }
                std::cout << "[net] client-1 (conn=" << cid << ")\n";
                break;
            }
            case RIFT_EVENT_PACKET_RECEIVED: {
                const RiftPacket& p = ev->data.packet;
                if (p.size == 0 || p.data == nullptr) return;

                bool resolved = false;
                ConnId cid = stable_from_raw(ev->data.packet.sender_id, resolved);
    #if DEV_SINGLE_CLIENT_FALLBACK && LOG_UNKNOWN_RAW_ONCE
                if (!resolved && cid && !warned_fallback_) {
                    warned_fallback_ = true;
                    std::cout << "[warn] raw client handle unmapped; attributing packets to the only live connection (dev fallback).\n";
                }
    #endif
                if (!cid) return;

                std::lock_guard<std::mutex> lk(inbox_mtx_);
                inbox_.push_back(Packet{ cid, resolved, std::vector<uint8_t>(p.data, p.data + p.size) });
                break;
            }
            default: break;
            }
        }

    private:
        RiftServerHandle server_ = nullptr;

        // TX worker
        std::jthread tx_thread_;
        std::mutex tx_mtx_;
        std::condition_variable tx_cv_;

        // mapping raw handle <-> stable conn id
        std::mutex map_mtx_;
        std::unordered_map<RiftClientId, ConnId> raw2conn_;
        std::unordered_map<ConnId, RiftClientId> conn2raw_;
        ConnId next_conn_id_{ 0 };
        bool warned_fallback_{ false };

        // inbox / events
        std::mutex inbox_mtx_;   std::vector<Packet> inbox_;
        std::mutex conn_mtx_;    std::vector<ConnEvent> conn_events_;
        std::unordered_set<ConnId> conns_active_;

        std::atomic<size_t> frames_sent_{ 0 }, bytes_sent_{ 0 };
    };
    // ===== Projectiles: collision groups/masks =====
    enum : short {
        COL_STATIC = 1 << 0,
        COL_CHARACTER = 1 << 1,
        COL_PROJECTILE = 1 << 2,
        COL_TERRAIN = 1 << 3,
        COL_MISC = 1 << 4,
    };

    static constexpr short kProjGroup = COL_PROJECTILE;
    static constexpr short kProjMask = COL_STATIC | COL_TERRAIN | COL_CHARACTER | COL_MISC;

    // ===================== Physics helpers =====================
    static bool RaycastGroundZ(btDynamicsWorld* w, float x, float y, float& outGroundZ) {
        if (!w) return false;
        const btVector3 from(x, y, btScalar(+50000));
        const btVector3 to(x, y, btScalar(-50000));
        struct OnlyStatics : btCollisionWorld::ClosestRayResultCallback {
            OnlyStatics(const btVector3& f, const btVector3& t) : btCollisionWorld::ClosestRayResultCallback(f, t) {
                m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
                m_collisionFilterMask = btBroadphaseProxy::StaticFilter
                    | btBroadphaseProxy::DefaultFilter
                    | btBroadphaseProxy::AllFilter;
            }
        } cb(from, to);
        w->rayTest(from, to, cb);
        if (!cb.hasHit()) return false;
        outGroundZ = (float)cb.m_hitPointWorld.getZ();
        return true;
    }

    static inline btRigidBody* FindBodyByEntity(RFPhys::World& world, uint32_t eid) {
        auto* w = world.raw(); if (!w) return nullptr;
        auto& arr = w->getCollisionObjectArray();
        for (int i = 0, n = arr.size(); i < n; ++i) {
            btCollisionObject* o = arr[i];
            if (!o) continue;
            if ((uint32_t)o->getUserIndex() == eid)
                if (btRigidBody* rb = btRigidBody::upcast(o)) return rb;
        }
        return nullptr;
    }

    struct IgnoreSelfRay : public btCollisionWorld::ClosestRayResultCallback {
        int ignoreUserIndex;
        IgnoreSelfRay(const btVector3& from, const btVector3& to, int ignore)
            : btCollisionWorld::ClosestRayResultCallback(from, to), ignoreUserIndex(ignore) {}
        btScalar addSingleResult(btCollisionWorld::LocalRayResult& rayResult, bool normalInWorldSpace) override {
            if (rayResult.m_collisionObject && rayResult.m_collisionObject->getUserIndex() == ignoreUserIndex)
                return 1.0f;
            return ClosestRayResultCallback::addSingleResult(rayResult, normalInWorldSpace);
        }
    };
    struct IgnoreSelfSweep : public btCollisionWorld::ClosestConvexResultCallback {
        int ignoreUserIndex;
        IgnoreSelfSweep(const btVector3& from, const btVector3& to, int ignore)
            : btCollisionWorld::ClosestConvexResultCallback(from, to), ignoreUserIndex(ignore) {
            m_collisionFilterMask = 0xFFFF;
        }
        bool needsCollision(btBroadphaseProxy* proxy0) const override {
            if (!ClosestConvexResultCallback::needsCollision(proxy0)) return false;
            const btCollisionObject* co =
                static_cast<const btCollisionObject*>(proxy0->m_clientObject);
            if (!co) return false;                              // ← important
            return co->getUserIndex() != ignoreUserIndex;       // skip only self
        }
    };
    static constexpr float kCapsuleRadius = 0.75f;
    static constexpr float kCapsuleCylHeight = 1.5f;
    static constexpr float kSpawnSkin = 0.10f;
    static inline float CapsuleCenterOffset() { return 0.5f * kCapsuleCylHeight + kCapsuleRadius + kSpawnSkin; }

    static bool SweepCapsuleDown(btDynamicsWorld* w, float x, float y, float& outCenterZ) {
        if (!w) return false;
        btCapsuleShapeZ cap(kCapsuleRadius, kCapsuleCylHeight);
        cap.setMargin(btScalar(0.0));
        btTransform from, to; from.setIdentity(); to.setIdentity();
        from.setOrigin(btVector3(x, y, 1000.0)); to.setOrigin(btVector3(x, y, -1000.0));
        btCollisionWorld::ClosestConvexResultCallback cb(from.getOrigin(), to.getOrigin());
        cb.m_collisionFilterMask = 0xFFFF;
        w->convexSweepTest(static_cast<const btConvexShape*>(&cap), from, to, cb);
        float rayGroundZ; const bool rayOk = RaycastGroundZ(w, x, y, rayGroundZ);
        if (cb.hasHit()) {
            const float sweepCenterZ = (float)(from.getOrigin().getZ()
                + (to.getOrigin().getZ() - from.getOrigin().getZ()) * cb.m_closestHitFraction);
            if (rayOk && std::fabs((rayGroundZ + CapsuleCenterOffset()) - sweepCenterZ) > 1.0f) {
                outCenterZ = rayGroundZ + CapsuleCenterOffset(); return true;
            }
            outCenterZ = sweepCenterZ + 0.02f; return true;
        }
        if (rayOk) { outCenterZ = rayGroundZ + CapsuleCenterOffset(); return true; }
        return false;
    }

    static bool SnapCapsuleToGround(btDynamicsWorld* w, btRigidBody* rb) {
        if (!w || !rb) return false;
        const btTransform cur = rb->getWorldTransform();
        const btVector3 o = cur.getOrigin();
        float groundZ; if (!RaycastGroundZ(w, (float)o.x(), (float)o.y(), groundZ)) return false;
        btTransform tf = cur; tf.setOrigin(btVector3(o.x(), o.y(), groundZ + CapsuleCenterOffset()));
        rb->setWorldTransform(tf); rb->setInterpolationWorldTransform(tf);
        rb->setLinearVelocity(btVector3(0, 0, 0)); rb->activate(true);
        return true;
    }

    struct SpawnPoint { float x, y, z; bool ok; };
    static SpawnPoint FindSafeSpawn(btDynamicsWorld* w, float x0, float y0, float maxRadius = 50.f) {
        if (!w) return { x0, y0, CapsuleCenterOffset(), false };
        float z; if (SweepCapsuleDown(w, x0, y0, z)) return { x0, y0, z, true };
        const float step = 1.0f, golden = 2.39996323f; const int N = (int)((maxRadius / step) * (maxRadius / step));
        for (int i = 1; i <= N; ++i) {
            float r = step * std::sqrt((float)i), a = golden * i;
            float x = x0 + r * std::cos(a), y = y0 + r * std::sin(a);
            if (SweepCapsuleDown(w, x, y, z)) return { x, y, z, true };
        }
        return { x0, y0, CapsuleCenterOffset(), false };
    }

    // === tiny 3-field header parser (LE) for fast-path ===
    static inline uint16_t rf_le16(const uint8_t* p) { return (uint16_t)p[0] | (uint16_t(p[1]) << 8); }
    static inline uint32_t rf_le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
    static inline float    rf_lef32(const uint8_t* p) { uint32_t u = rf_le32(p); float f; std::memcpy(&f, &u, 4); return f; }
    struct RF_ParsedHdr { bool ok = false; uint16_t kind = 0, ver = 0; uint32_t len = 0; const uint8_t* body = nullptr; };
    static RF_ParsedHdr rf_parse_hdr_3field(const uint8_t* data, size_t n) {
        RF_ParsedHdr H; if (n < 8) return H;
        const uint16_t k = rf_le16(data + 0);
        const uint16_t v = rf_le16(data + 2);
        const uint32_t L = rf_le32(data + 4);
        if (8ull + (uint64_t)L > n) return H;
        H.ok = true; H.kind = k; H.ver = v; H.len = L; H.body = data + 8; return H;
    }

    // --- little-endian pack helpers (server->client raw frames) ---
    static inline void rf_pack_le64(std::vector<uint8_t>& out, uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }

    // ===================== RAW32 directory scan helpers =====================
    namespace TerrainScan {
        using Key = TerrainTileKey;
        static bool ParseXYPatterned(const std::string& pattern, const std::string& stem, int& x, int& y) {
            {
                std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
                std::smatch m; if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
            }
            const size_t px = pattern.find("{x}"); const size_t py = pattern.find("{y}");
            if (px != std::string::npos && py != std::string::npos) {
                const bool firstIsX = px < py;
                std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)"); std::smatch m;
                if (std::regex_match(stem, m, re)) {
                    int a = std::stoi(m[1]), b = std::stoi(m[2]);
                    if (firstIsX) { x = a; y = b; }
                    else { y = a; x = b; } return true;
                }
            }
            return false;
        }
        static std::vector<Key> FindTilesInDir(const std::filesystem::path& root, const std::string& pattern) {
            std::vector<Key> out; if (!std::filesystem::exists(root)) return out;
            std::unordered_set<int64_t> seen;
            auto makeKey = [&](int x, int y) { Key k{ x, y }; const int64_t kk = TerrainKey(k.x, k.y); if (seen.insert(kk).second) out.push_back(k); };
            for (auto& e : std::filesystem::directory_iterator(root)) {
                if (!e.is_regular_file()) continue; auto p = e.path();
                const bool ok = !p.has_extension() || p.extension() == ".raw" || p.extension() == ".r32" || p.extension() == ".bin" || p.extension() == ".png";
                if (!ok) continue;
                int x = 0, y = 0; if (ParseXYPatterned(pattern, p.stem().string(), x, y)) makeKey(x, y);
            }
            std::sort(out.begin(), out.end(), [](const Key& a, const Key& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
            return out;
        }
    }

    // ===================== Abilities bus adapter =====================
    struct ServerAbilitiesBus : public RiftAbilities::IBus {
        struct Backref { std::unordered_map<uint32_t, std::vector<RF::EntityID>>* owned; RiftNetTransport* net; } ref;
        explicit ServerAbilitiesBus(Backref r) : ref(r) {}
        bool conn_to_player(uint32_t conn, RF::EntityID& out) override {
            auto& owned = *ref.owned; auto it = owned.find(conn); if (it == owned.end() || it->second.empty()) return false; out = it->second.front(); return true;
        }
        void send_to(uint32_t conn, const std::vector<uint8_t>& bytes) override { ref.net->send_to(conn, bytes.data(), (uint32_t)bytes.size()); }
    };

    // ===== Ability Will cost table =====
    static int WillCostForAbility(uint32_t ability_id) {
#ifdef A_PLAYER_SOLAR_L1_SOLAR_BURST
        if (ability_id == A_PLAYER_SOLAR_L1_SOLAR_BURST) return 20;
#endif
        (void)ability_id;
        return 10;
    }


    // ===================== Minimal AOI Grid =====================
    struct AoiGrid {
        struct CellCoord { int x, y; };
        static inline CellCoord cell_of(float px, float py) {
            const float s = RFK::AOI_CELL_M;
            return { (int)std::floor(px / s), (int)std::floor(py / s) };
        }
        static inline int64_t pack(int cx, int cy) { return (int64_t(cx) << 32) ^ (uint32_t)cy; }

        // cell -> entity list
        std::unordered_map<int64_t, std::vector<uint32_t>> cell2ents;
        // entity -> packed cell
        std::unordered_map<uint32_t, int64_t> ent2cell;

        void on_spawn(uint32_t eid, float px, float py) { move(eid, px, py); }
        void on_despawn(uint32_t eid) {
            auto it = ent2cell.find(eid);
            if (it == ent2cell.end()) return;
            const int64_t key = it->second; ent2cell.erase(it);
            auto itc = cell2ents.find(key);
            if (itc == cell2ents.end()) return;
            auto& v = itc->second;
            v.erase(std::remove(v.begin(), v.end(), eid), v.end());
            if (v.empty()) cell2ents.erase(itc);
        }
        void move(uint32_t eid, float px, float py) {
            const auto cc = cell_of(px, py);
            const int64_t key = pack(cc.x, cc.y);
            auto it = ent2cell.find(eid);
            if (it != ent2cell.end() && it->second == key) return; // stayed in same cell

            // remove from old
            if (it != ent2cell.end()) {
                auto itc = cell2ents.find(it->second);
                if (itc != cell2ents.end()) {
                    auto& v = itc->second;
                    v.erase(std::remove(v.begin(), v.end(), eid), v.end());
                    if (v.empty()) cell2ents.erase(itc);
                }
            }
            // add to new
            ent2cell[eid] = key;
            cell2ents[key].push_back(eid);
        }

        // Gather entity IDs inside a circle (cx,cy,r). Returns <= max_out; unsorted (distance filter later).
        void query_circle(float cx, float cy, float radius,
            uint32_t max_out, std::vector<uint32_t>& out_ids) const
        {
            out_ids.clear();
            const float s = RFK::AOI_CELL_M;
            const int minx = (int)std::floor((cx - radius) / s);
            const int maxx = (int)std::floor((cx + radius) / s);
            const int miny = (int)std::floor((cy - radius) / s);
            const int maxy = (int)std::floor((cy + radius) / s);

            for (int cyi = miny; cyi <= maxy; ++cyi) {
                for (int cxi = minx; cxi <= maxx; ++cxi) {
                    const int64_t key = pack(cxi, cyi);
                    auto itc = cell2ents.find(key);
                    if (itc == std::end(cell2ents)) continue;
                    const auto& v = itc->second;
                    for (uint32_t eid : v) {
                        out_ids.push_back(eid);
                        if (out_ids.size() >= max_out) return;
                    }
                }
            }
        }
    };
        
    // ---- Rate gate for inventory/kit UI messages ----
    struct RateGate {
        double rps = 5.0, burst = 5.0, tok = 5.0; std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
        bool take(double n = 1.0) { auto now = std::chrono::steady_clock::now(); double dt = std::chrono::duration<double>(now - t).count(); t = now; tok = std::min(burst, tok + dt * rps); if (tok >= n) { tok -= n; return true; } return false; }
    };
    std::unordered_map<RiftNetTransport::ConnId, RateGate> inv_lane_;

    #pragma pack(push, 1)
    struct ProgressHUDBodyLE {
        uint16_t classLevel;
        uint32_t classXP;
        uint32_t classXPMax;
        uint16_t resonanceLevel;
        uint32_t resonanceXP;
        uint32_t resonanceXPMax;
    };
    #pragma pack(pop)
    static_assert(sizeof(ProgressHUDBodyLE) == 20, "ProgressHUDBodyLE must be 20 bytes");
#if !RFS_USE_SHARDWORLD
    // ==== Multi-tile physics grid (authoritative server) ====
    struct TileSim {
        int ix = 0, iz = 0;                       // tile indices
        RFPhys::World world;                      // one Bullet world wrapper per tile
        btVector3     anchor{ 200,200,200 };              // world anchor for this tile (ix*Cell, 0, iz*Cell)
        std::vector<btCollisionObject*> statics;  // terrain statics (optionally with halo)
        std::unordered_set<uint32_t> entities;    // eid_u32 membership (dynamics)
        bool active = false;                      // stepped this frame (has players/AOI)
    };

    struct SimGrid {
        float Cell = 512.f;                       // tile size (m)
        float Halo = 24.f;                        // overlap border we keep in both neighbors
        std::unordered_map<int64_t, std::unique_ptr<TileSim>> tiles;  // key -> tile
        std::unordered_map<uint32_t, int64_t> where;                  // eid -> tile key

        static inline int64_t key(int ix, int iz) {
            return (int64_t(ix) << 32) ^ (uint32_t)iz;
        }
        static inline void ixiz(float x, float y, float cell, int& ix, int& iz) {
            ix = (int)std::floor(x / cell);
            iz = (int)std::floor(y / cell);
        }
    };
#endif

    // ============== Server =====================
    struct RiftSyncServer::Impl : public RiftServerDispatch::IHandlers {
    public:
        // Components (equipment assembly)
        std::unique_ptr<RiftComponents::IPartsCatalog> parts_;
        std::unique_ptr<RiftComponents::ITriplets>     triplets_;
        std::unique_ptr<RiftComponents::Engine>        compEngine_;

        // Elements/Crafting registries & engines (for materials pipeline)
        std::unique_ptr<RiftElements::Registry> elReg_;
        std::unique_ptr<RiftElements::Engine>   elEng_;
        std::unique_ptr<RiftCraft::Registry>    crReg_;
        std::unique_ptr<RiftCraft::Engine>      crEng_;

        // ==== Progress & Ascension sidecar (alpha) ====
        struct XPEvent { uint64_t whoChar; uint32_t addClass; uint32_t addRes; };
        AscensionService ascension_;                         // server-wide service
        std::unordered_map<uint32_t /*conn*/, uint64_t /*charId*/> conn2char_;
        bool ConsoleAscDump();
        bool ConsoleAscRank(uint32_t nodeId);

        // ==== Minimal QuestLog (alpha) ====
        struct QuestEntry { uint32_t id; std::string title; uint32_t cur; uint32_t need; bool done; };
        std::unordered_map<uint64_t /*charId*/, std::vector<QuestEntry>> quests_;

        uint64_t current_tick_{ 0 };
        uint64_t next_snapshot_tick_{ 0 };
        uint32_t snapshot_period_ticks_{ 1 };
        uint64_t last_send_ns_{ 0 }; // optional: backpressure guard

        // Physics accumulator state
        uint64_t phys_accum_us_{ 0 };

        // AOI
        AoiGrid aoi_;
        // ===== Console commands =====
        std::mutex cmd_mtx_;
        std::deque<riftcmd::Command> cmd_q_;

        void enqueue_command(const riftcmd::Command& c) {
            std::lock_guard<std::mutex> lk(cmd_mtx_);
            cmd_q_.push_back(c);
        }
        // ===== Lifespan tracker (seconds -> despawn later) =====
        struct TimedLife { uint64_t tick_expire; RF::EntityID id; };
        std::vector<TimedLife> life_; // small; pruned each tick

        // ===== Wave manager =====
        struct Wave {
            std::string tag;
            RF::ArchetypeID archetype{ 0 };
            RiftAPI::Vec3 pos{ 0,0,0 };
            float radius{ 0.f };
            uint16_t team{ 0 };
            std::string aiPreset;
            uint32_t count{ 1 };
            float intervalSec{ 3.f };
            uint32_t burstsLeft{ 0 };
            uint64_t nextTick{ 0 };
        };
        std::unordered_map<std::string, Wave> waves_;

        bool init(uint32_t dt_us, uint64_t start_tick) {
            clock_.init(dt_us, start_tick);
#if RFS_USE_SHARDWORLD
            world_.init(rshard::WorldConfig{ RFK::AOI_CELL_M, 24.f });
            (void)world_.buildTerrainFromEnv(); // returns # tiles; OK to ignore
            // expose sizes to the small shim so existing code that reads grid_.Cell/Halo compiles
            grid_.Cell = world_.cellMeters();
            grid_.Halo = world_.haloMeters();
#endif


            frame_.reserve(RFK::SNAP_RESERVE_BYTES);
            shard_.init(
                rshard::Config{ dt_us, (uint16_t)RFK::SNAPSHOT_HZ },
                /*send*/ [this](rshard::ConnId c, const uint8_t* p, uint32_t n) { net_.send_to(c, p, n); },
                /*list*/ [this](std::vector<rshard::ConnId>& out) { net_.get_active_conns(out); }
            );
            // compute snapshot period in *server ticks*
            const double sim_hz = 1'000'000.0 / double(clock_.dt_us());
            const double period_ticks = std::max(1.0, std::round(sim_hz / double(RFK::SNAPSHOT_HZ)));
            snapshot_period_ticks_ = (uint32_t)period_ticks;
            next_snapshot_tick_ = start_tick;  // send first frame immediately

            // ---- Physics world (Z-up)
            RFPhys::World::CreateDesc physDesc{};
            physDesc.gravity = { 0, 0, -9.81f };
            physDesc.enableMultithread = true;
            physDesc.solverPoolSize = 12;
            if (!phys_.init(physDesc)) { std::cerr << "[phys] init failed\n"; return false; }

    #if RF_PHYS_SOLVER_TWEAKS
            if (auto* w = phys_.raw()) {
                btContactSolverInfo& si = w->getSolverInfo();
                si.m_numIterations = 6;
                si.m_splitImpulse = 1;
                si.m_solverMode |= SOLVER_SIMD;
                si.m_solverMode &= ~SOLVER_USE_2_FRICTION_DIRECTIONS;

                btDispatcherInfo& di = w->getDispatchInfo();
                di.m_enableSatConvex = true;
                di.m_useContinuous = false;
            }
    #endif

            // ---- TerrainService: load RAW32 grid and attach to Bullet
            if (!build_terrain_from_env()) { std::cerr << "[terrain] WARNING: no tiles loaded; using empty flat world.\n"; }
            for (auto& tb : terrain_bodies_) {
                btCollisionObject* o = tb.body; auto* rb = btRigidBody::upcast(o);
                auto* sh = o ? o->getCollisionShape() : nullptr;
                auto* h = o ? o->getBroadphaseHandle() : nullptr;
                std::cout << "[terrain-dump] rigid=" << (rb ? 1 : 0)
                    << " flags=" << (o ? o->getCollisionFlags() : -1)
                    << " group=" << (h ? h->m_collisionFilterGroup : -1)
                    << " mask=" << (h ? h->m_collisionFilterMask : -1)
                    << " shape=" << (sh ? sh->getName() : "<null>") << "\n";
            }

            // ---- Abilities wiring
            abilities_bus_ = std::make_unique<ServerAbilitiesBus>(ServerAbilitiesBus::Backref{ &owned_, &net_ });
            abilities_ = std::make_unique<RiftAbilities::Module>(state_, phys_, *abilities_bus_);
            // ---- Monsters (JSON tables) ----
            {
                const std::filesystem::path monPath = "./data/monsters/monsters_v1.json";
                if (!load_monsters_from(monPath)) {
                    std::cerr << "[monsters] WARN: no monsters loaded from " << monPath.string() << "\n";
                }
            }

            // ---- Bind local gameplay API with physics hooks (no TileSim leakage)
            PhysicsHooks hooks;



            hooks.teleport_set = [this](RF::EntityID id, const RiftAPI::Vec3& p, float yaw) {
                const uint32_t u = eid_u32(id);
                if (TileSim* T = tile_of_eid(u)) {
                    if (btRigidBody* rb = find_rb_in_tile(*T, u)) {
                        btTransform tf = rb->getWorldTransform();
                        tf.setOrigin(btVector3(p.x - T->anchor.x(), p.y - T->anchor.y(), p.z));
                        rb->setWorldTransform(tf);
                        rb->setInterpolationWorldTransform(tf);
                        const btScalar vz = rb->getLinearVelocity().getZ();
                        rb->setLinearVelocity(btVector3(0, 0, vz));
                        rb->activate(true);
                    }
                }
                RF::Transform xf{ p.x, p.y, p.z, yaw };
                state_.set_transform(id, xf);
                };

            hooks.set_desired_vel = [this](RF::EntityID id, const RiftAPI::Vec3& v) {
                const uint32_t u = eid_u32(id);
                if (u == 0) return;

                // drop non-finite or absurd velocities
                auto finite = [](float x) { return std::isfinite(x) && std::fabs(x) < 1e4f; };
                if (!finite(v.x) || !finite(v.y)) return;

                // drop if entity is already gone
                if (!state_.is_alive(id)) return;

                npc_vel_staged_[u] = { v.x, v.y };
                };



            hooks.wake_body = [this](RF::EntityID id) {
                const uint32_t u = eid_u32(id);
                if (TileSim* T = tile_of_eid(u)) {
                    if (btRigidBody* rb = find_rb_in_tile(*T, u)) rb->activate(true);
                }
                };

            hooks.los_ray_world = [this](const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) -> bool {
                // ShardWorld path: ray in the tile that contains point A
                btDynamicsWorld* w = world_for_pos(a.x, a.y);
                if (!w) return true;
                auto& T = world_.ensureTileAtWorld(a.x, a.y);

                const btVector3 fromL(a.x - T.anchor.x(), a.y - T.anchor.y(), a.z + 0.6f);
                const btVector3 toL(b.x - T.anchor.x(), b.y - T.anchor.y(), b.z + 0.6f);

                btCollisionWorld::ClosestRayResultCallback cb(fromL, toL);
                cb.m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
                cb.m_collisionFilterMask = btBroadphaseProxy::StaticFilter
                    | btBroadphaseProxy::DefaultFilter
                    | btBroadphaseProxy::DebrisFilter;
                w->rayTest(fromL, toL, cb);
                return !cb.hasHit();
                };


            hooks.fire_hitscan = [this](RF::EntityID shooter, const RiftAPI::Vec3& tgt) {
                ::RiftHandler::Shared::Vec3 t{ tgt.x, tgt.y, tgt.z };
                (void)test_projectile_raycast(shooter, &t, /*range*/18.0f);
                };


            api_ = MakeLocalAPI(state_, hooks);
            {
                auto& A = api_.get();
                A.meleeSwing = [this](RF::EntityID npc, float r, int /*dmg*/) {
                    (void)test_melee_capsule_sweep(npc, r);
                    };

                A.fireBow = [this](RF::EntityID npc, const RiftAPI::Vec3& tgt, float r, int dmg) {
                    if (abilities_) abilities_->npc_fire_bow(npc, { tgt.x, tgt.y, tgt.z }, r, dmg);
                    };
            }

            ai_ = std::make_unique<RiftAI::Brain>(api_);
            // after: api_ = MakeLocalAPI(state_, hooks); ai_ = std::make_unique<RiftAI::Brain>(api_);
            auto& ad = api_.get();
            std::cout << "[ai.bind] getXf=" << bool(ad.getTransform)
                << " isAlive=" << bool(ad.isAlive)
                << " setVel=" << bool(ad.setDesiredVelocity)
                << " tagCollect=" << bool(ad.tagCollect)
                << " los=" << bool(ad.losRay)
                << " fire=" << bool(ad.fireRay)
                << "\n";

            state_.set_on_despawn([this](RF::EntityID id) {
                // AOI out first
                aoi_.on_despawn(eid_u32(id));
                // then usual cleanup
                phys_.removeBody(eid_u32(id));
                input_.erase(eid_u32(id));
                auto it = std::find_if(ids_.begin(), ids_.end(), [&](RF::EntityID e) { return eid_u32(e) == eid_u32(id); });
                if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
                //unregister_npc(id);
                });

            cnt_.window_start_tick = start_tick;
            cnt_.frames_sent_start = net_.frames_sent();
            budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
            return true;
        }

        static std::array<uint8_t, 16> parseGuidStringToBytes(const std::string& in)
        {
            auto hex = [](char c)->int {
                if (c >= '0' && c <= '9') return c - '0';
                c |= 0x20; if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                return -1;
                };
            std::string s; s.reserve(32);
            for (char c : in) if (c != '{' && c != '}' && c != '-' && c != ' ') s.push_back(c);
            if (s.size() != 32) return {};
            for (char c : s) if (hex(c) < 0) return {};

            auto read_u32 = [&](int o) { uint32_t v = 0; for (int i = 0; i < 8; i++) v = (v << 4) | hex(s[o + i]); return v; };
            auto read_u16 = [&](int o) { uint16_t v = 0; for (int i = 0; i < 4; i++) v = (uint16_t)((v << 4) | hex(s[o + i])); return v; };
            auto read_u8 = [&](int o) { return (uint8_t)((hex(s[o]) << 4) | hex(s[o + 1])); };

            uint32_t d1 = read_u32(0);
            uint16_t d2 = read_u16(8);
            uint16_t d3 = read_u16(12);
            uint8_t  d4[8];
            for (int i = 0; i < 8; i++) d4[i] = read_u8(16 + 2 * i);

            std::array<uint8_t, 16> out{};
            out[0] = (uint8_t)(d1 & 0xFF); out[1] = (uint8_t)((d1 >> 8) & 0xFF);
            out[2] = (uint8_t)((d1 >> 16) & 0xFF); out[3] = (uint8_t)((d1 >> 24) & 0xFF);
            out[4] = (uint8_t)(d2 & 0xFF); out[5] = (uint8_t)((d2 >> 8) & 0xFF);
            out[6] = (uint8_t)(d3 & 0xFF); out[7] = (uint8_t)((d3 >> 8) & 0xFF);
            for (int i = 0; i < 8; i++) out[8 + i] = d4[i];
            return out;
        }


        bool start_network(uint16_t port) { return net_.init(port); }

        void spawn_entities(uint32_t n) {
            auto* w = phys_.raw();
            float sx = 0.0f, sy = RFK::TOPDOWN_PLANE_Y, searchR = 50.0f;
            pick_xy_over_terrain(sx, sy, searchR);

            for (uint32_t i = 0; i < n; ++i) {
                const float off = 1.25f * float(i);
                SpawnPoint sp = FindSafeSpawn(w, sx + off, sy, std::max(searchR, 50.0f));

                RF::MonsterCreateParams mp{};
                mp.archetype_id = RF::EntityFlags{ 1 };
                mp.initial_transform = RF::Transform{ sp.x, sp.y, sp.z, 0.0f };
                mp.level = 1 + (i % 5);

                RF::EntityID id = state_.create_monster(mp);
                ids_.push_back(id);
                spawn_physics_for(id, mp.initial_transform);
#if !defined(NDEBUG)
                if (auto* Tchk = tile_of_eid(eid_u32(id))) {
                    if (auto* Rchk = find_rb_in_tile(*Tchk, eid_u32(id))) {
                        assert(Rchk->getUserIndex() == (int)eid_u32(id) && "UserIndex not set on dynamic capsule!");
                    }
                }
#endif

                register_npc(id, "grunt"); // default AI for demo spawns

            }
            std::cout << "Spawned " << n << " entities (safe-probed)\n";
        }
        // Example: reuse your clustered spawner but mark as non-combative
        void spawn_city_wanderers(uint32_t n) {
            spawn_entities_clustered(n, /*ringRadiusM=*/150.f, /*clusters=*/8, /*clusterRadius=*/7.5f, /*make_ai=*/false);
            // Change the AI preset on those new IDs to "wander"
            for (uint32_t k = 0; k < n; ++k) {
                RF::EntityID id = ids_.back(); ids_.pop_back(); // or however you collect created ids
                ids_.push_back(id);
                register_npc(id, "wander"); // <- uses new type and seeds home
            }
        }

        // Replace the previous spawn_entities_clustered(...) with this one
        void spawn_entities_clustered(uint32_t n,
            float ringRadiusM = 150.f,
            int   clusters = 6,
            float clusterRadius = 8.f,
            bool  make_ai = true)
        {
            auto* w = phys_.raw();

            // Centerpoint over terrain
            float cx0 = 0.0f, cy0 = RFK::TOPDOWN_PLANE_Y, searchR = ringRadiusM + clusterRadius + 10.f;
            pick_xy_over_terrain(cx0, cy0, searchR);

            // Normalize cluster count (>=1) as a single int we reuse everywhere
            const int C = std::max(1, clusters);

            // Members per cluster (ceil), all-int math on the outside
            const int perCluster = std::max(1, static_cast<int>(std::ceil(static_cast<float>(n) / static_cast<float>(C))));

            const float golden = 2.39996323f; // Vogel spiral

            for (uint32_t i = 0; i < n; ++i) {
                // Which cluster on the ring?
                const int   ci = static_cast<int>(static_cast<int>(i) % C);
                const float theta = 2.0f * 3.14159265f * static_cast<float>(ci) / static_cast<float>(C);

                // Cluster center on ring
                const float ccx = cx0 + ringRadiusM * std::cos(theta);
                const float ccy = cy0 + ringRadiusM * std::sin(theta);

                // Position within the cluster: golden-angle disk
                const int   k = static_cast<int>(i / static_cast<uint32_t>(C)) + 1;   // 1..perCluster
                const float t = golden * static_cast<float>(k);
                const float r = clusterRadius * std::sqrt(static_cast<float>(k) / static_cast<float>(perCluster));
                const float ox = r * std::cos(t);
                const float oy = r * std::sin(t);

                // Terrain-safe placement
                SpawnPoint sp = FindSafeSpawn(w, ccx + ox, ccy + oy, std::max(searchR, 50.0f)); // both floats

                RF::MonsterCreateParams mp{};
                mp.archetype_id = RF::EntityFlags{ 1 };
                mp.initial_transform = RF::Transform{ sp.x, sp.y, sp.z, 0.0f };
                mp.level = 1 + (i % 5);

                RF::EntityID id = state_.create_monster(mp);
                ids_.push_back(id);
                spawn_physics_for(id, mp.initial_transform);
                if (make_ai) register_npc(id, "grunt");
            }

            std::cout << "Spawned " << n << " clustered entities "
                << "(clusters=" << C << ", ring=" << ringRadiusM
                << "m, clusterR=" << clusterRadius << "m)\n";
        }

        
        void tick_once() {
            using Perf::ScopeTimer;
            const uint64_t t = clock_.tick();
            current_tick_ = t;
            const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;

            handle_conn_events();
            drain_and_apply_commands();   // << apply any console commands this tick
            shard_.tick();

            // Drain & dispatch
            {
                Perf::ScopeTimer TT;
                std::vector<RiftNetTransport::Packet> packets;
                net_.drain_packets(packets);

                for (auto& p : packets) {
                    if (p.conn == 0) continue;
                    current_conn_ = p.conn;

                    bool handled = false;

                    // 3-field header parse (your helper)
                    const auto H = rf_parse_hdr_3field(p.bytes.data(), p.bytes.size());
                    if (H.ok && H.ver == RWire::kVersion &&
                        H.kind == (uint16_t)RWire::Kind::C2S_Ping) {
                        shard_.on_packet(p.conn, p.bytes.data(), (uint32_t)p.bytes.size());
                        continue; // stop handling Ping locally
                    }
                    // ===== Require ClientHello before anything else =====

                    if (H.kind == static_cast<uint16_t>(RWire::Kind::C2S_ClientHello)) {
                        if (H.len >= sizeof(ClientHelloBody)) {
                            ClientHelloBody b{};
                            std::memcpy(&b, H.body, sizeof(ClientHelloBody)); // LE fields by layout
                            ConnGate& g = gate_[current_conn_];

                            // Check protocol
                            if (b.proto != Version::PROTOCOL) {
                                S2C::S2C_JoinFailed fail{};
                                fail.reason_code = 1001;       // PROTOCOL_MISMATCH
                                fail.reason_tag = Version::PROTOCOL; // server expects
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, fail);
                                net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                                handled = true;
                            }
                            else if (b.launcherBuild < Version::MIN_LAUNCHER_BUILD) {
                                S2C::S2C_JoinFailed fail{};
                                fail.reason_code = 1002;       // LAUNCHER_TOO_OLD
                                fail.reason_tag = Version::MIN_LAUNCHER_BUILD;
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, fail);
                                net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                                handled = true;
                            }
                            else if (b.clientBuild < Version::MIN_CLIENT_BUILD || !Version::build_allowed(b.clientBuild)) {
                                S2C::S2C_JoinFailed fail{};
                                fail.reason_code = 1003;       // CLIENT_UPGRADE_REQUIRED
                                fail.reason_tag = Version::MIN_CLIENT_BUILD;
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, fail);
                                net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                                handled = true;
                            }
                            else {
                                g.hello_ok = true;
                                g.caps = b.caps;
                                g.clientBuild = b.clientBuild;
                                g.launcherBuild = b.launcherBuild;
                                handled = true; // consumed
                            }
                        }
                        else {
                            // malformed hello -> reject
                            S2C::S2C_JoinFailed fail{};
                            fail.reason_code = 1000; // MALFORMED_HELLO
                            fail.reason_tag = 0;
                            std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, fail);
                            net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                            handled = true;
                        }
                    }
                    if (H.kind == (uint16_t)RWire::Kind::C2S_LoginCredentials) {
                        C2S::LoginCredentialsMsg m = C2S::LoginCredentialsMsg::Unpack(H.body, H.len);
                        On(m);
                        handled = true;
                    }
                    else if (H.kind == (uint16_t)RWire::Kind::C2S_SessionResume) {
                        C2S::SessionResumeMsg m = C2S::SessionResumeMsg::Unpack(H.body, H.len);
                        On(m);
                        handled = true;
                    }
                    else if (H.kind == (uint16_t)RWire::Kind::C2S_RedeemKey) {
                        C2S::RedeemKeyMsg m = C2S::RedeemKeyMsg::Unpack(H.body, H.len);
                        On(m);
                        handled = true;
                    }
                    if (H.kind == (uint16_t)RWire::Kind::C2S_SessionToken) {
                        if (H.len == 16 && H.body) {
                            int64_t userId = 0;
                            if (DB::validateSessionGUID(reinterpret_cast<const uint8_t*>(H.body), userId)) {
                                auto& g = gate_[current_conn_];
                                g.token_ok = true;
                                g.userId = (uint64_t)userId;
                                conn2user_[current_conn_] = static_cast<uint64_t>(userId);

                                int64_t charId = 0;
                                if (DB::getOrCreateCharacter(userId, charId)) {
                                    conn2char_[current_conn_] = (uint64_t)charId;
                                    shard_.set_conn_identity(current_conn_, (uint64_t)userId, (uint64_t)charId);
                                    // Only spawn AFTER we know the charId, so we can hydrate position/progression.
                                    RF::EntityID player = spawn_player_for(current_conn_, /*charId=*/(uint64_t)charId);
                                    uint64_t cid = charId;
                                    auto& cs = g_chars[cid];
                                    if (cs.bag.view().grid.empty()) {
                                        cs.bag = RiftBag::Bag({}, &kValidator);
                                        uint32_t slot;
                                        cs.bag.addToGrid(RiftBag::StableId("WEAPON:STARTER_SWORD_OF_WILL"), "seed", &slot);
                                        cs.bag.addToGrid(RiftBag::StableId("WEAPON:STARTER_RIFLE_OF_WILL"), "seed", &slot);
                                        cs.bag.addToGrid(RiftBag::StableId("WEAPON:STARTER_BOW_OF_WILL"), "seed", &slot);
                                        // Equip Sword into L0/A/Left by default if you want:
                                        auto iid = cs.bag.view().grid[0] ? cs.bag.view().grid[0]->iid : 0;
                                        (void)cs.bag.equipWeapon(0, RiftBag::SetAB::A, RiftBag::Hand::Left, iid, /*lvl*/1);
                                    }

                                    // Load progression + quests
                                    DB::AscSnapshot asc{}; std::vector<DB::QuestRow> qs;
                                    if (DB::loadCharacter(charId, asc, qs)) {
                                        // copy into your in-memory structures
                                        AscCharState& ds = ascension_.ofChar((uint64_t)charId);
                                        ds.cl = asc.cl; ds.cx = asc.cx; ds.rl = asc.rl; ds.rx = asc.rx;
                                        ds.nodes.clear();
                                        for (auto& kv : asc.nodes) ds.nodes[kv.first].rank = kv.second;

                                        // (optional) copy quest rows into quests_[charId]
                                        auto& qv = quests_[(uint64_t)charId];
                                        qv.clear();
                                        for (auto& q : qs) qv.push_back({ (uint32_t)q.questId, "", (uint32_t)q.progress, 0u, q.done });
                                    }

                                    // Inventory: use (userId,charId) — see section 2 below
                                    seed_inventory_for(current_conn_, (uint64_t)userId, (uint64_t)charId);

                                    // Progress HUD after hydration
                                    send_progress_hud(current_conn_, it_or_first_owned(current_conn_));

                                    // JoinSuccess (if not already sent)
                                    S2C::S2C_JoinSuccess ok{
                                        (uint64_t)eid_u32(it_or_first_owned(current_conn_)),
                                        (uint16_t)(1'000'000 / RFK::DT_US),
                                        RWire::kVersion,
                                        0u
                                    };
                                    {
                                        const uint32_t myNetId = RFNet::to_net_id(it_or_first_owned(current_conn_));
                                        std::vector<uint8_t> raw;
                                        raw.reserve(8 + 4);
                                        RWire::Header hh{ (uint16_t)RWire::Kind::S2C_JoinSuccess, RWire::kVersion, 4u };
                                        RWire::PackHeader(raw, hh);
                                        RiftHandler::Wire::PackScalarLE(raw, myNetId);
                                        net_.send_to(current_conn_, raw.data(), (uint32_t)raw.size());
                                    }

                                    std::vector<uint8_t> b; RiftHandler::Pack(b, ok);
                                    net_.send_to(current_conn_, b.data(), (uint32_t)b.size());
                                }
                                else {
                                    // token OK but couldn’t get/create character
                                    S2C::S2C_JoinFailed fail{}; fail.reason_code = 2002; // CHAR_CREATE_FAILED
                                    std::vector<uint8_t> b; RiftHandler::Pack(b, fail);
                                    net_.send_to(current_conn_, b.data(), (uint32_t)b.size());
                                }
                            }
                            else {
                                S2C::S2C_JoinFailed fail{}; fail.reason_code = 2001; // AUTH_EXPIRED_OR_REVOKED
                                std::vector<uint8_t> b; RiftHandler::Pack(b, fail);
                                net_.send_to(current_conn_, b.data(), (uint32_t)b.size());
                            }
                        }
                        handled = true;
                        continue;
                    }


                    // If any non-hello arrives before hello_ok, drop it (except maybe Ping)
                    if (!gate_[current_conn_].hello_ok &&
                        H.kind != static_cast<uint16_t>(RWire::Kind::C2S_ClientHello) &&
                        H.kind != static_cast<uint16_t>(RWire::Kind::C2S_Ping)) {
                        handled = true;
                    }
                    if (handled) { /* hello path done */ }

                    // ---- C2S inventory handlers ----
                    if (H.ok && H.ver == RWire::kVersion) {
                        // C2S_RequestInventory
                        if (H.kind == static_cast<uint16_t>(RWire::Kind::C2S_RequestInventory)) {
                            auto& gate = inv_lane_[current_conn_];
                            if (gate.take()) {
                                // ensure per-conn inventory objects exist
                                if (!inventories_.count(current_conn_)) {
                                    inventories_[current_conn_] = std::make_unique<RI::Inventory>(
                                        triplets_.get(), parts_.get(), compEngine_.get()
                                    );
                                    inv_view_[current_conn_] = SimpleInvView{};
                                    ensure_simple_inv_state_for(current_conn_); // (see B.3)
                                }

                                // build & send summary
                                S2C::S2C_InventorySummary s{};
                                build_inventory_summary(current_conn_, s);   // (see B.4)
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, s);
                                net_.send_to(current_conn_, bytes.data(), static_cast<uint32_t>(bytes.size()));
                            }
                            handled = true;
                        }
                        else if (H.kind == (uint16_t)RWire::Kind::C2S_MoveGrid) {
                            auto m = C2S::MoveGridMsg::Unpack(H.body, H.len); // fields: from (u32), to (s32)
                            if (auto itC = conn2char_.find(current_conn_); itC != conn2char_.end()) {
                                auto& cs = g_chars[itC->second];
                                if (auto d = cs.bag.moveGrid(m.from, (int32_t)m.to)) {
                                    ServerSendDelta(net_, current_conn_, *d);
                                }
                            }
                            handled = true;
                        }
                        // C2S_SwapActiveSet (Tab)
                        else if (H.kind == static_cast<uint16_t>(RWire::Kind::C2S_SwapActiveSet)) {
                            auto& gate = inv_lane_[current_conn_];
                            if (gate.take()) {
                                auto& v = inv_view_[current_conn_]; // default-constructs if missing
                                v.activeSetB = !v.activeSetB;

                                S2C::S2C_ActiveSetChanged ack{};
                                ack.activeLoadout = v.activeLoadout;
                                ack.activeSetB = v.activeSetB;
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ack);
                                net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                            }
                            handled = true;
                        }

                        // C2S_SetActiveLoadout (body: u8)
                        else if (H.kind == static_cast<uint16_t>(RWire::Kind::C2S_SetActiveLoadout)) {
                            auto& gate = inv_lane_[current_conn_];
                            if (gate.take()) {
                                uint8_t L = 0;
                                if (H.len >= 1 && H.body) L = H.body[0];
                                auto& v = inv_view_[current_conn_];
                                v.activeLoadout = L;

                                S2C::S2C_ActiveSetChanged ack{};
                                ack.activeLoadout = v.activeLoadout;
                                ack.activeSetB = v.activeSetB;
                                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ack);
                                net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
                            }
                            handled = true;
                        }
                    }
                    if (handled) continue;
                    else if (H.kind == (uint16_t)RWire::Kind::C2S_ChatSend) {
                        C2S::ChatSendMsg m{};
                        // Use your existing Unpack shim
                        size_t off = 0;
                        if (RiftHandler::Wire::Unpack(H.body, H.len, m, nullptr)) {
                            auto& gate = chat_gate_[current_conn_];
                            if (gate.take()) {
                                // Optional anti-empty/whitespace check
                                auto hasGraph = std::find_if(m.text.begin(), m.text.end(),
                                    [](unsigned char ch) {return !std::isspace(ch); }) != m.text.end();
                                if (hasGraph) route_chat(current_conn_, m);
                            }
                            // else silently ignore rate-limited
                        }
                        handled = true;
                    }


    #if RF_FAST_INPUT_DECODE
                    if (try_handle_inputs_fast(p.bytes, p.conn)) continue;
    #endif
                    (void)RiftServerDispatch::DispatchC2S(p.bytes.data(),
                        static_cast<uint32_t>(p.bytes.size()),
                        *this);
                }
                budgets_.pump.sample(TT.elapsed_ns());
            }


            if constexpr (RFK::DEMO_AUTOPILOT) {
                if (!ids_.empty()) {
                    const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
                    auto eid = ids_[0];
                    apply_input(eid, 0.75f * std::cos(ang), 0.75f * std::sin(ang), 0.0f);
                }
            }
            state_.flush_destruction_queue();
            //update_npc_ai(dt_s);
            if (ai_) ai_->update(dt_s);
            // Apply inputs
            {
                for (auto& kv : input_) {
                    kv.second.inactive_s += dt_s;
                    if (kv.second.inactive_s > 0.20f) kv.second.sprint = false;  // auto-clear after 200 ms idle
                }

                state_.for_each_entity([&](RF::EntityID e) {
                    const uint32_t id = eid_u32(e);
                    RF::Transform t{}; if (!state_.get_transform(e, t)) return;

                    float strafe = 0.f, forward = 0.f, yawRate = 0.f;
                    auto it = input_.find(id);
                    const bool hasRecentInput = (it != input_.end() && it->second.inactive_s < 0.100f);

#if RF_CAM_FACE_MOUSE
                    if (it != input_.end()) {
                        const float ax = it->second.camF.x;
                        const float ay = it->second.camF.y;
                        const float a2 = ax * ax + ay * ay;
                        if (a2 > 1e-6f) {
                            const float targetYaw = rf_yaw_from_forward2D(ax, ay);
#if RF_YAW_SMOOTH
                            t.yaw = rf_smooth_damp_yaw(t.yaw, targetYaw, /*lambda*/12.0f, dt_s);
#else
                            t.yaw = targetYaw;
#endif
                            if (hasRecentInput) yawRate = 0.0f; // don't fight camera
                        }
                    }
#endif
                  

                    // Use updated yaw for movement basis
                    const float c = std::cos(t.yaw), s = std::sin(t.yaw);

                    if (hasRecentInput) {
                        strafe = it->second.strafe;
                        forward = it->second.forward;
                        yawRate = it->second.yawRate;
                        // Compute desired yaw from camera forward (aim_direction)
                        {
                            const auto& st = it->second;
                            const float ax = st.camF.x, ay = st.camF.y;
                            const float a2 = ax * ax + ay * ay;
                            if (a2 > 1e-6f) {
                                // Your world basis uses forward = (-sin(yaw), +cos(yaw))
                                const float desiredYaw = std::atan2(-ax, ay);

                                // Rotate current yaw toward desired with a capped angular speed
                                const float maxFollowRate = 6.0f; // rad/s (~343°/s) – tune to taste
                                auto wrapPi = [](float a) {
                                    if (a > 3.14159265f) a -= 6.28318531f;
                                    if (a < -3.14159265f) a += 6.28318531f;
                                    return a;
                                    };
                                float dy = wrapPi(desiredYaw - t.yaw);
                                const float step = std::clamp(dy, -maxFollowRate * dt_s, maxFollowRate * dt_s);
                                t.yaw = wrapPi(t.yaw + step);
                            }
                        }

                        float speed = RFK::INPUT_SPEED;
                        if (it->second.sprint) speed *= RFK::SPRINT_MULT;

                        const float vx = (c * strafe - s * forward) * speed;
                        const float vy = (s * strafe + c * forward) * speed;

                        t.yaw += yawRate * 0.45f * (it->second.sprint ? RFK::SPRINT_YAW_SCALE : 1.0f) * dt_s;

                        if (btDynamicsWorld* w_local = world_for_eid(id)) {
                            if (TileSim* T_local = tile_of_eid(id)) {
                                if (btRigidBody* rb = find_rb_in_tile(*T_local, id)) {
                                    const btScalar vz = rb->getLinearVelocity().getZ();
                                    rb->setLinearVelocity(btVector3(vx, vy, vz));
                                    if (std::fabs(vx) + std::fabs(vy) > 0.001f) rb->activate(true);
                                }
                            }
                        }
                    }

                    // ALWAYS wrap & commit (so aim-only frames take effect)
                    t.yaw = rf_wrapPI(t.yaw);
                    state_.set_transform(e, t);

                    // else: no recent input -> do NOT touch velocity or yaw; preserve AI’s settings
                    });
            }

       

             // ---- Commit staged NPC velocities (single place that touches Bullet) ----
            // After ai_->update(dt_s); before physics step:
             if (!npc_vel_staged_.empty()) {
                 for (auto it = npc_vel_staged_.begin(); it != npc_vel_staged_.end(); ++it) {
                     const uint32_t u = it->first;
                     const float vx = it->second.first;
                     const float vy = it->second.second;

                     if (!std::isfinite(vx) || !std::isfinite(vy)) continue;
                     RF::EntityID eid = eid_from_u32(u);
                     if (!state_.is_alive(eid)) continue;

                     TileSim* T = tile_of_eid(u);
                     if (!T) continue;

                     btRigidBody* rb = find_rb_in_tile(*T, u);
                     if (!rb) continue;

                     // Keep Z as-is; wake only if we actually move
                     const btScalar vz = rb->getLinearVelocity().getZ();
                     rb->setLinearVelocity(btVector3(vx, vy, vz));
                     if (std::fabs(vx) + std::fabs(vy) > 0.001f) rb->activate(true);
                 }
                 npc_vel_staged_.clear();
             }

            // periodic autosave (every 10 seconds)
            const uint64_t ticks_per_10s = (uint64_t)std::llround(10.0 * (1'000'000.0 / RFK::DT_US));
            if (last_auto_save_tick_ == 0) last_auto_save_tick_ = current_tick_;
            if (current_tick_ - last_auto_save_tick_ >= ticks_per_10s) {
                last_auto_save_tick_ = current_tick_;
                /*for (auto& kv : conn2char_) {
                    const uint64_t cid = kv.second;
                    if (!dirty_[cid]) continue;

                    const AscCharState& ds = ascension_.ofChar(cid);
                    DB::AscSnapshot snap = ToDbAsc(ds);

                    std::vector<DB::QuestRow> qrows;
                    if (auto itq = quests_.find(cid); itq != quests_.end()) {
                        for (const auto& q : itq->second) qrows.push_back({ (int)q.id, (int)q.cur, q.done });
                    }

                    const uint8_t* rv = (rowver_.count(cid) ? rowver_[cid].data() : nullptr);
                    std::array<uint8_t, 8> newRv{};
                    if (DB::saveCharacterJson((int64_t)cid, snap, qrows, rv, &newRv)) {
                        rowver_[cid] = newRv;
                        dirty_[cid] = false;
                    }
                }*/
            }

            // === Per-tile step + migration ===
            uint64_t total_ns = 0;
            int steps = 0;
            phys_accum_us_ += clock_.dt_us();


#if RFS_USE_SHARDWORLD
            while (phys_accum_us_ >= RFK::PHYS_STEP_US && steps < RFK::PHYS_MAX_CATCHUP) {
                const float fixedDt = float(RFK::PHYS_STEP_US) * 1e-6f;

                // mark tiles inactive
                world_.forEachTile([&](TileSim& T) { T.active = false; });

                // mark tiles that contain players as active
                for (auto& kv : owned_) {
                    if (kv.second.empty()) continue;
                    RF::Transform p{}; if (!state_.get_transform(kv.second.front(), p)) continue;
                    auto& T = world_.ensureTileAtWorld(p.px, p.py);
                    T.active = true;
                }

                // step active tiles
                world_.forEachTile([&](TileSim& T) {
                    if (!T.active && T.entities.empty()) return;
                    Perf::ScopeTimer PT;
                    T.world.step(fixedDt, /*maxSubsteps*/1, /*fixedTimeStep*/fixedDt);
                    total_ns += PT.elapsed_ns();
                    });
                // ---- Migrate dynamics that left the safe region (ShardWorld) ----
                const float half = world_.cellMeters() * 0.5f;
                const float safe = half - world_.haloMeters();

                world_.forEachTile([&](TileSim& T) {
                    if (T.entities.empty()) return;

                    std::vector<uint32_t> move; move.reserve(T.entities.size());
                    for (uint32_t eid : T.entities) {
                        btRigidBody* rb = world_.findBody(eid);
                        if (!rb) continue;
                        const btVector3 oL = rb->getWorldTransform().getOrigin(); // LOCAL in T
                        if (oL.x() < -safe || oL.x() > safe || oL.y() < -safe || oL.y() > safe) {
                            move.push_back(eid);
                        }
                    }

                    for (uint32_t eid : move) {
                        btRigidBody* rb = world_.findBody(eid);
                        if (!rb) continue;

                        // WORLD position = local + anchor
                        const btVector3 worldP = rb->getWorldTransform().getOrigin() + T.anchor;

                        // Choose destination tile by WORLD XY
                        int jx = 0, jz = 0;
                        rshard::ShardWorld::SimGrid::ixiz((float)worldP.x(), (float)worldP.y(), world_.cellMeters(), jx, jz);
                        if (jx == T.ix && jz == T.iz) continue;

                        // Rebase into destination tile local space and attach
                        auto& B = world_.ensureTile(jx, jz);
                        btDynamicsWorld* wA = T.world.raw();
                        btDynamicsWorld* wB = B.world.raw();

                        wA->removeRigidBody(rb);
                        btTransform tf = rb->getWorldTransform();
                        tf.setOrigin(worldP - B.anchor);
                        rb->setWorldTransform(tf);
                        rb->setInterpolationWorldTransform(tf);
                        rb->activate(true);
                        wB->addRigidBody(rb, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);

                        // update membership (ShardWorld keeps eid→tile maps internally; we mirror set membership)
                        T.entities.erase(eid);
                        B.entities.insert(eid);
                        // If you maintain any external eid→tile index, update it here too.
                    }
                    });

                phys_accum_us_ -= RFK::PHYS_STEP_US;
                ++steps;
            }
            if (steps == RFK::PHYS_MAX_CATCHUP && phys_accum_us_ >= RFK::PHYS_STEP_US) {
                phys_accum_us_ = 0;
            }
#else
            while (phys_accum_us_ >= RFK::PHYS_STEP_US && steps < RFK::PHYS_MAX_CATCHUP) {
                const float fixedDt = float(RFK::PHYS_STEP_US) * 1e-6f;

                // mark tiles active if they have players nearby
                for (auto& kv : grid_.tiles) kv.second->active = false;
                for (auto& kv : owned_) {
                    if (kv.second.empty()) continue;
                    RF::Transform p{}; if (!state_.get_transform(kv.second.front(), p)) continue;
                    int ix = 0, iz = 0; SimGrid::ixiz(p.px, p.py, grid_.Cell, ix, iz);
                    auto it = grid_.tiles.find(SimGrid::key(ix, iz));
                    if (it != grid_.tiles.end()) it->second->active = true;
                }

                // step each active/occupied tile + migrate (legacy)
                for (auto& kv : grid_.tiles) {
                    TileSim& T = *kv.second;
                    if (!T.active && T.entities.empty()) continue;

                    Perf::ScopeTimer PT;
                    T.world.step(fixedDt, /*maxSubsteps*/1, /*fixedTimeStep*/fixedDt);
                    total_ns += PT.elapsed_ns();

                    // ... legacy migration stays here ...
                }

                phys_accum_us_ -= RFK::PHYS_STEP_US;
                ++steps;
            }
            if (steps == RFK::PHYS_MAX_CATCHUP && phys_accum_us_ >= RFK::PHYS_STEP_US) {
                phys_accum_us_ = 0;
            }
#endif

            budgets_.phys.sample(total_ns);


            // Pull poses back from tile-local to WORLD and update AOI
            state_.for_each_entity([&](RF::EntityID e) {
                const uint32_t id = eid_u32(e);
                TileSim* T = tile_of_eid(id);
                if (!T) return;
                btRigidBody* rb = find_rb_in_tile(*T, id);
                if (!rb) return;

                const btTransform& bt = rb->getWorldTransform();   // LOCAL in tile
                const btVector3 o = bt.getOrigin() + T->anchor;    // WORLD

                RF::Transform t{}; if (!state_.get_transform(e, t)) return;
                t.px = (float)o.x(); t.py = (float)o.y(); t.pz = (float)o.z();
                state_.set_transform(e, t);

                aoi_.move(id, t.px, t.py);
                });
           // <-- process arrow contacts + TTL/migration

			
            // ---- Command-driven systems ----
            tick_waves();

            // Timed lifespans cleanup
            if (!life_.empty()) {
                const uint64_t now = current_tick_;
                size_t w = 0;
                for (size_t i = 0; i < life_.size(); ++i) {
                    if (life_[i].tick_expire <= now) {
                        destroy_entity(life_[i].id);
                    }
                    else {
                        life_[w++] = life_[i];
                    }
                }
                life_.resize(w);
            }
            tick_arrows(dt_s);
            // ---- Combat tick (regen, OOC timers, channels) ----
            std::vector<RFCombat::Combatant> views;
            views.reserve(256);
            std::vector<RF::EntityID> eids;

            state_.for_each_entity([&](RF::EntityID eid) {
                if (!state_.is_alive(eid)) return;
                eids.push_back(eid);
                views.push_back(ensureCombatant(eid));
                });

            // advance combat
            if (!views.empty()) {
                combat_.tick(double(clock_.dt_us()) / 1'000'000.0, views.data(), views.size());
                // write back (optional if you don't have a setter; HP/Will already get applied on damage paths)
                for (size_t i = 0; i < views.size(); ++i) {
                    combatByEid_[eid_u32(eids[i])].c = views[i];
                    writeBackCombatant(eids[i]);
                }
            }

            // Build + send AOI snapshots — **only at SNAPSHOT_HZ**
            if (t >= next_snapshot_tick_) {
                next_snapshot_tick_ = t + snapshot_period_ticks_;

                // Copy active connections
                std::vector<RiftNetTransport::ConnId> conns;
                net_.get_active_conns(conns);

                uint64_t total_snap_ns = 0;
                uint64_t total_send_ns = 0;

                for (auto conn : conns) {
                    // AOI center: player's transform (first owned)
                    auto it = owned_.find(conn);
                    if (it == owned_.end() || it->second.empty()) continue;
                    const RF::EntityID player = it->second.front();

                    RF::Transform pt{};
                    if (!state_.get_transform(player, pt)) continue;

                    // Query AOI cells quickly, then **strict distance filter to 150 m**
                    std::vector<uint32_t> candidates;
                    aoi_.query_circle(pt.px, pt.py, RFK::AOI_RADIUS_M, RFK::AOI_MAX_ENTS * 2, candidates);

                    std::vector<RF::EntityID> include;
                    include.reserve(std::min<size_t>(RFK::AOI_MAX_ENTS, candidates.size() + 1));

                    const float r2 = RFK::AOI_RADIUS_M * RFK::AOI_RADIUS_M;
                    auto try_add = [&](uint32_t eid_u) {
                        RF::Transform tt{};
                        RF::EntityID ee = eid_from_u32(eid_u);
                        if (!state_.get_transform(ee, tt)) return;
                        const float dx = tt.px - pt.px, dy = tt.py - pt.py;
                        if ((dx * dx + dy * dy) <= r2) include.push_back(ee);
                        };

                    // Always include the player first
                    include.push_back(player);

                    for (uint32_t eid_u : candidates) {
                        if (eid_u == eid_u32(player)) continue;
                        if (include.size() >= RFK::AOI_MAX_ENTS) break;
                        try_add(eid_u);
                    }

                    // Build + send per-conn snapshot
                    SnapshotStatsLite stats{};
                    std::vector<uint8_t> frame_local;

                    {
                        Perf::ScopeTimer TT;
                        (void)build_snapshot_for_ids(state_, include, frame_local, &stats);
                        total_snap_ns += TT.elapsed_ns();
                    }
                    frame_ = frame_local; // keep for logging

                    cnt_.snapshot_bytes += stats.frame_bytes;
                    auto crc32 = [](const uint8_t* p, size_t n) {
                        uint32_t c = 0xFFFFFFFFu; for (size_t i = 0; i < n; i++) {
                            c ^= p[i];
                            for (int k = 0; k < 8; k++) { c = (c >> 1) ^ (0xEDB88320u & (-(int)(c & 1))); }
                        }
                        return ~c;
                        };
                    if ((current_tick_ % (snapshot_period_ticks_ * 25)) == 0) {
                        const uint32_t snap_crc = crc32(frame_local.data(), frame_local.size());
                        std::cout << "[snap] conn=" << conn << " bytes=" << frame_local.size()
                            << " crc=0x" << std::hex << snap_crc << std::dec << "\n";
                    }

                    {
                        Perf::ScopeTimer TT;
                        net_.send_snapshot_to(conn, frame_local);
                        total_send_ns += TT.elapsed_ns();
                    }
                }

                budgets_.snap.sample(total_snap_ns);
                budgets_.send.sample(total_send_ns);

                last_snapshot_tick_ = t;
            }

    #if RFS_HAS_SELF_CHECK
            if (!ids_.empty()) {/* hooks */ }
    #endif

            if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
                budgets_.end_window_apply();
                print_window_stats(t);
                reset_window_counters(t);
                budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
            }
            clock_.step();
        }

#if RFS_USE_SHARDWORLD
        void shutdown() {
            // Clean up projectiles (bodies are in per-tile worlds)
            if (!arrows_.empty()) {
                for (auto& kv : arrows_) {
                    ArrowProj& ap = kv.second;
                    if (ap.body) {
                        if (TileSim* T = world_.tileOfEid(kv.first)) {
                            T->world.raw()->removeRigidBody(ap.body);
                        }
                        else {
                            // fall back to indices if present
                            TileSim& Tf = world_.ensureTile(ap.ix, ap.iz);
                            Tf.world.raw()->removeRigidBody(ap.body);
                        }
                        if (btMotionState* ms = ap.body->getMotionState()) delete ms;
                        if (btCollisionShape* sh = ap.body->getCollisionShape()) delete sh;
                        delete ap.body;
                    }
                }
                arrows_.clear();
                proj_counts_.clear();
            }

            // Global phys wrapper shutdown (separate from tile worlds)
            phys_.shutdown();

            // Terrain bookkeeping owned by legacy path; safe to clear
            terrain_bodies_.clear();
        }
#else
        // (keep your legacy shutdown() here)
#endif



    private: // ====== C2S Handlers ======
#if RFS_USE_SHARDWORLD
        // ---- ShardWorld thin surface (keeps old call sites intact) ----
        using TileSimAlias = rshard::ShardWorld::TileSim;


        btDynamicsWorld* world_for_pos(float wx, float wy) {
            auto& T = world_.ensureTileAtWorld(wx, wy);
            return T.world.raw();
        }

        TileSimAlias* tile_of_eid(uint32_t eid) {
            return world_.tileOfEid(eid); // nullptr if not found
        }


        void spawn_physics_for(RF::EntityID eid, const RF::Transform& t) {
            world_.addCapsule(eid_u32(eid), t);
            RF::Transform t0{};
            if (state_.get_transform(eid, t0)) {
                aoi_.on_spawn(eid_u32(eid), t0.px, t0.py);
                world_.aoiOnSpawn(eid_u32(eid), t0.px, t0.py);
            }
            input_.erase(eid_u32(eid));
        }
#endif

        void On(const C2S::LoginCredentialsMsg& m)
        {
            // Rate-limit logins per-conn (simple token bucket or your RateGate)
            auto& gate = inv_lane_[current_conn_];
            if (!gate.take()) { send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false); return; }

            // 1) Lookup user creds
            int64_t userId = 0;
            std::string phc;
            std::vector<uint8_t> argonRaw;
            if (!DB::selectUserCredsByEmail(m.email, userId, phc, argonRaw)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::BadCredentials, nullptr, 0, 0, "", false);
                return;
            }
            // 2) Verify password
            if (!verify_password_argon2(phc, m.password)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::BadCredentials, nullptr, 0, 0, "", false);
                return;
            }

            // 3) Entitlements
            bool has = false;
            if (!DB::userHasAccess(userId, m.channel, has) || !has) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::NoAccess, nullptr, 0, 0, "", false);
                return;
            }

            // 4) Version gate
            BuildInfo bi{};
            if (!DB::getActiveBuild(m.channel, bi)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false);
                return;
            }
            if (!m.clientVersion.empty() && m.clientVersion != bi.version) {
                send_update_directive_and_close(current_conn_, bi);
                return;
            }

            // 5) Character + session
            int64_t charId = 0;
            if (!DB::getOrCreateCharacter(userId, charId)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false);
                return;
            }
            // cache identity on this connection (lets RedeemKey work immediately)
            conn2user_[current_conn_] = static_cast<uint64_t>(userId);
            conn2char_[current_conn_] = static_cast<uint64_t>(charId);
            std::string sid;
            if (!DB::issueSession(userId, sid) || sid.size() < 36) { // GUID string expected
                send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false);
                return;
            }
            uint8_t sid16[16]{};
            auto g = parseGuidStringToBytes(sid); // you already have this helper in the client; reuse server-side equivalent
            std::memcpy(sid16, g.data(), 16);

            // 6) Resolve username (optional: from Users table)
            std::string username = m.email; // fallback if you don’t have a username field
            // e.g. DB::getUsername(userId, username);

            // 7) Respond to launcher with session
            send_login_result(current_conn_, 1, S2C::LoginFailReason::OK, sid16, (uint64_t)userId, (uint64_t)charId, username, true);

            // Launcher side: will disconnect and start the game client with --session=<sid>
        }
        void On(const C2S::SessionResumeMsg& m)
        {
            // Version check
            BuildInfo bi{};
            if (!DB::getActiveBuild(m.channel, bi)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false);
                return;
            }
            if (!m.clientVersion.empty() && m.clientVersion != bi.version) {
                send_update_directive_and_close(current_conn_, bi);
                return;
            }

            // Validate session
            int64_t userId = 0;
            if (!DB::validateSessionGUID(m.sessionGuid, userId) || userId == 0) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::BadCredentials, nullptr, 0, 0, "", false);
                return;
            }

            // Entitlements
            bool has = false;
            if (!DB::userHasAccess(userId, m.channel, has) || !has) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::NoAccess, nullptr, 0, 0, "", false);
                return;
            }

            // Character
            int64_t charId = 0;
            if (!DB::getOrCreateCharacter(userId, charId)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::ServerBusy, nullptr, 0, 0, "", false);
                return;
            }
            conn2user_[current_conn_] = static_cast<uint64_t>(userId);
            conn2char_[current_conn_] = static_cast<uint64_t>(charId);
            // Echo session back, include identity
            std::string username; /* DB::getUsername(userId, username)  */
            send_login_result(current_conn_, 1, S2C::LoginFailReason::OK, m.sessionGuid, (uint64_t)userId, (uint64_t)charId, username, true);
        }

        void On(const C2S::RedeemKeyMsg& m)
        {
            // You need the authenticated user for redeem; simplest is require a prior OK login on this conn,
            // OR extend RedeemKeyMsg to include sessionGuid and validate it here again.

            // Example if you cached user per-conn after a successful login:
            auto it = conn2char_.find(current_conn_);
            if (it == conn2char_.end()) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::BadCredentials, nullptr, 0, 0, "", false);
                return;
            }
            uint64_t charId = it->second;
            // resolve userId back from charId if needed, or cache conn -> userId
            auto itu = conn2user_.find(current_conn_);
            if (itu == conn2user_.end()) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::BadCredentials, nullptr, 0, 0, "", false);
                return;
            }
            uint64_t userId = itu->second;
            conn2user_[current_conn_] = (uint64_t)userId;

            std::string reason;
            if (!DB::redeemKey((int64_t)userId, m.code, reason)) {
                send_login_result(current_conn_, 0, S2C::LoginFailReason::NoAccess, nullptr, 0, 0, "", false);
                return;
            }
            // Now the user has access; return ok (session issuance stays in LoginCredentials handler)
            uint8_t dummy[16]{}; // not issuing new session here
            send_login_result(current_conn_, 1, S2C::LoginFailReason::OK, dummy, (uint64_t)userId, (uint64_t)charId, /*username*/"", true);
        }

        void On(const C2S::MovementInputMsg& m) override {
            const float strafe = m.local_direction_intent.x;
            const float forward = m.local_direction_intent.y;

            auto it = owned_.find(current_conn_);
            if (it == owned_.end() || it->second.empty()) {
                std::cout << "  (warn: client has no owned entities) conn=" << current_conn_ << "\n";
                return;
            }
            const RF::EntityID eid = it->second.front();
            apply_input(eid, strafe, forward, 0.0f);
            // Stash camera/mouse forward from message aim (XY projected & normalized)
            {
                const uint32_t key = eid_u32(eid);
                auto& st = input_[key];
                float ax = m.aim_direction.x, ay = m.aim_direction.y;
                const float l2 = ax * ax + ay * ay;
                if (l2 > 1e-8f) {
                    const float inv = 1.0f / std::sqrt(l2);
                    st.camF.x = ax * inv; st.camF.y = ay * inv; st.camF.z = 0.0f;
                }
            }

            if (abilities_) {
                Shared::Vec3 dir = m.aim_direction;
                if (std::fabs(dir.x) + std::fabs(dir.y) + std::fabs(dir.z) < 1e-6f)
                    dir = m.local_direction_intent;
                abilities_->on_rift_dir_intent(current_conn_, dir);
            }
        }
        void On(const C2S::TurnIntentMsg& m) override {
#if !RF_CAM_FACE_MOUSE
            const float delta_deg = m.turn_delta_degrees;
            const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;
            const float yawRate = (delta_deg * 3.14159265f / 180.0f) / std::max(dt_s, 1e-6f);
            auto it = owned_.find(current_conn_);
            if (it == owned_.end() || it->second.empty()) return;
            const RF::EntityID eid = it->second.front();
            apply_input(eid, 0.0f, 0.0f, yawRate);
#else
            (void)m; // ignored in camera-face mode
#endif
        }


        void On(const C2S::RiftStepActivationMsg& m) override {
            auto it = owned_.find(current_conn_);
            if (it == owned_.end() || it->second.empty()) return;
            const RF::EntityID eid = it->second.front();

            if (!riftstep_ready(eid)) {
                const uint64_t remain_ticks = riftstep_cd_until_[eid_u32(eid)] - current_tick_;
                const double remain_ms = double(remain_ticks) * double(clock_.dt_us()) / 1000.0;
                std::cout << "[rift] DENY (cooldown) eid=" << eid_u32(eid)
                    << " remain_ms=" << remain_ms << "\n";
                std::cout << "[rift] recv intent=" << (int)m.directional_intent << " conn=" << current_conn_ << "\n";
                return;
            }
            do_riftstep_physics_and_emit(current_conn_, eid, m);
            arm_riftstep_cd(eid, 1.25);
        }

        void On(const C2S::BasicAttackIntentMsg& /*m*/) override {
            auto it = owned_.find(current_conn_);
            if (it == owned_.end() || it->second.empty()) return;
            const RF::EntityID eid = it->second.front();
            if (!gcd_ready(eid)) return;
            // Enter combat as soon as the player sends a viable attack outside safezone.
            bool viable = true;
            bool inSafezone = false; // TODO: hook your real safe-zone test here
            auto& cv = ensureCombatant(eid);
            combat_.onAttackCommand(cv, viable, inSafezone);

            auto itIn = input_.find(eid_u32(eid));
            bool camValid = false;
            Shared::Vec3 camF{};
            if (itIn != input_.end()) {
                camF = itIn->second.camF;
                const float a2 = camF.x * camF.x + camF.y * camF.y;
                camValid = (a2 > 1e-6f);
            }
            switch (active_weapon_mode(current_conn_)) {
            case WeaponMode::Melee:
                (void)test_melee_capsule_sweep(eid, 2.6f);
                break;

            case WeaponMode::Bow: {
                Shared::Vec3 camTgt{};
                bool useAim = false;
                if (camValid) {
                    RF::Transform me{}; (void)state_.get_transform(eid, me);
                    const float range = 55.0f;
                    camTgt.x = me.px + camF.x * range;
                    camTgt.y = me.py + camF.y * range;
                    camTgt.z = me.pz + 1.5f;
                    useAim = true;
                }
                (void)fire_bow(eid, useAim ? &camTgt : nullptr);
                break;
            }
            case WeaponMode::Gun: {
                Shared::Vec3 camTgt{};
                bool useAim = false;
                if (camValid) {
                    RF::Transform me{}; (void)state_.get_transform(eid, me);
                    const float range = 22.0f;
                    camTgt.x = me.px + camF.x * range;
                    camTgt.y = me.py + camF.y * range;
                    camTgt.z = me.pz + 1.2f;
                    useAim = true;
                }
                (void)test_projectile_raycast(eid, useAim ? &camTgt : nullptr, /*range*/18.0f);
                break;
            }

            default:
                (void)test_melee_capsule_sweep(eid, 2.6f);
                break;
            }

            double gcdMs = 0.30;                   // melee default
            switch (active_weapon_mode(current_conn_)) {
            case WeaponMode::Gun: gcdMs = 0.20; break;   // snappier
            case WeaponMode::Bow: gcdMs = 0.45; break;   // placeholder “draw”
            default: break;
            }
            arm_gcd(eid, gcdMs);
        }

        void On(const C2S::QuitMsg& /*m*/) override {
            // Save pose and persistence is already done in Disconnect handler,
            // but if you want to force immediate drop:
            RiftNetTransport::ConnId c = current_conn_;
            // push any final acks, then:
            // (Your transport likely has a close; if not, let client’s disconnect suffice.)
        }

        void On(const C2S::UseAbilityMsg& m) override {
            auto it = owned_.find(current_conn_);
            if (it == owned_.end() || it->second.empty()) return;
            const RF::EntityID eid = it->second.front();
            if (!gcd_ready(eid)) return;
            bool viable = true;
            bool inSafezone = false;
            auto& cv = ensureCombatant(eid);
            combat_.onAttackCommand(cv, viable, inSafezone);

            RF::StatsComponent stats{};
            const int willCost = WillCostForAbility(m.ability_id);
            if (state_.get_stats(eid, stats)) {
                if (stats.will < willCost) {
                    std::cout << "[ability] DENY (no will) eid=" << eid_u32(eid)
                        << " have=" << stats.will << " need=" << willCost << "\n";
                    return;
                }
            }
    #ifdef RF_STATE_HAS_SPEND_WILL
            if (!state_.spend_will(eid, willCost)) return;
    #endif
            Shared::Vec3 tgt = m.target_position;
            const bool hasTgt = (std::fabs(tgt.x) + std::fabs(tgt.y) + std::fabs(tgt.z)) > 1e-5f;
            const Shared::Vec3* aim = hasTgt ? &tgt : nullptr;

            switch (active_weapon_mode(current_conn_)) {
            case WeaponMode::Melee:
                (void)test_melee_capsule_sweep(eid, 2.8f);
                break;
            case WeaponMode::Bow:
                (void)fire_bow(eid, aim);
                break;
            case WeaponMode::Gun:
                (void)test_projectile_raycast(eid, aim, 22.0f);
                break;
            default:
                (void)test_melee_capsule_sweep(eid, 2.8f);
                break;
            }
            arm_gcd(eid, 0.30);

        }

        void On(const C2S::InteractMsg& /*m*/) override {}

        void On(const C2S::PingMsg& m) override {
            (void)m; // shard handles Ping in the fast-path; stub to satisfy IHandlers
        }


        void On(const C2S::JoinRequestMsg& /*m*/) override {
            // Do NOT spawn here. We spawn after session token (C2S_SessionToken).
            const auto first = it_or_first_owned(current_conn_);
            const uint32_t player_id = eid_u32(first);

            S2C::S2C_JoinSuccess ok{
                static_cast<uint64_t>(player_id),
                static_cast<uint16_t>(1'000'000 / RFK::DT_US),
                RWire::kVersion,
                0u
            };
            std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ok);
            net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
            std::cout << "[join] conn=" << current_conn_ << " -> eid=" << player_id << "\n";
        }

        // Global GCD for action pacing
        std::unordered_map<uint32_t, uint64_t> gcd_until_;
        bool gcd_ready(RF::EntityID e) const {
            auto it = gcd_until_.find(eid_u32(e)); return it == gcd_until_.end() || current_tick_ >= it->second;
        }
        void arm_gcd(RF::EntityID e, double sec) {
            const uint64_t us = (uint64_t)std::llround(sec * 1'000'000.0);
            gcd_until_[eid_u32(e)] = current_tick_ + (us + clock_.dt_us() - 1) / clock_.dt_us();
        }

        // RiftStep cooldown
        std::unordered_map<uint32_t, uint64_t> riftstep_cd_until_;
        static uint64_t ticks_from_us(uint64_t us, uint32_t dt_us) { return (us + dt_us - 1) / dt_us; }
        bool riftstep_ready(RF::EntityID eid) const {
            const uint32_t id = eid_u32(eid);
            auto it = riftstep_cd_until_.find(id);
            return it == riftstep_cd_until_.end() || current_tick_ >= it->second;
        }
        void arm_riftstep_cd(RF::EntityID eid, double seconds) {
            const uint64_t cd_us = (uint64_t)std::llround(seconds * 1'000'000.0);
            const uint64_t cd_ticks = ticks_from_us(cd_us, clock_.dt_us());
            riftstep_cd_until_[eid_u32(eid)] = current_tick_ + cd_ticks;
        }

    private: // ====== helpers ======
        // ===== Inventories per connection (alpha, in-memory) =====
        struct SimpleInvView {
            uint8_t activeLoadout = 0;
            bool    activeSetB = false;
            // (Optionally: stash any lightweight “bag” if you want to show rows later)
        };
        std::unordered_map<RiftNetTransport::ConnId, SimpleInvView> inv_view_;
        // Real Phase-2 inventories based on your new RiftInventory class
        std::unordered_map<RiftNetTransport::ConnId, std::unique_ptr<RI::Inventory>> inventories_;

        // ---- Progression sidecar (alpha) ----

        void ensure_simple_inv_state_for(RiftNetTransport::ConnId c) {
            (void)bags_[c]; (void)equips_[c]; (void)loadouts_[c]; // default construct if missing
        }

        void seed_inventory_for(RiftNetTransport::ConnId conn, uint64_t /*userId*/, uint64_t /*charId*/) {
            // Construct real RI::Inventory (not used heavily yet, but kept for future assemble/swap)

            inventories_[conn] = std::make_unique<RI::Inventory>(triplets_.get(), parts_.get(), compEngine_.get());
            const uint32_t DEF_SWORD_WILL = StableDefId("WEAPON:SWORD_OF_WILL");
            const uint32_t DEF_RIFLE_WILL = StableDefId("WEAPON:RIFLE_OF_WILL");
            const uint32_t DEF_BOW_WILL = StableDefId("WEAPON:LONGBOW_OF_WILL");

            // View state defaults
            inv_view_[conn] = SimpleInvView{};
            ensure_simple_inv_state_for(conn);

            // Set active loadout = 1 as requested
            inv_view_[conn].activeLoadout = 1;
            inv_view_[conn].activeSetB = false; // show A by default

            // Seed items:
            auto nextIid = [&]() { return iid_counter_.fetch_add(1, std::memory_order_relaxed); };

            // Equip Sword of Will into Loadout 1, Set A, Main Hand
            {
                SimpleItem sword{ nextIid(), DEF_SWORD_WILL, /*kind*/0 };
                loadouts_[conn].aMain = sword;
            }

            // Put Rifle of Will and Bow of Will into Bag slots 0 and 1
            {
                SimpleItem rifle{ nextIid(), DEF_RIFLE_WILL, 0 };
                SimpleItem bow{ nextIid(), DEF_BOW_WILL,   0 };
                auto& bag = bags_[conn].slots;
                bag[0] = rifle;
                bag[1] = bow;
                // All other 30 slots remain empty
            }

            // Send initial summary so client UI has a consistent view
            S2C::S2C_InventorySummary s{};
            build_inventory_summary(conn, s);
            std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, s);
            net_.send_to(conn, bytes.data(), (uint32_t)bytes.size());
        }


        enum class WeaponMode : uint8_t { None, Melee, Bow, Gun };

        WeaponMode active_weapon_mode(RiftNetTransport::ConnId /*conn*/) const {
            return WeaponMode::Melee; // until Phase 2 wires real equipment
        }


        // ====== Arrow projectile state ======
        struct ArrowProj {
            RF::EntityID eid{};
            btRigidBody* body{ nullptr };
            float        ttl{ 0.f };
            uint32_t     owner{ 0 };
            float        ignoreOwnerFor{ 0.0f };
            bool         alive{ true };
            bool         stuck{ false };
            int          pierce_left{ 0 };
#if RFS_USE_SHARDWORLD
            int          ix{ 0 }, iz{ 0 };   // current tile indices (ShardWorld)
#endif
        };

        std::unordered_map<uint32_t, ArrowProj> arrows_; // key: eid_u32(proj)
        // Per-owner projectile limits
        std::unordered_map<uint32_t, int> proj_counts_;
        int max_proj_per_owner_ = 32;  // tune

        struct ArrowContactCB : public btCollisionWorld::ContactResultCallback {
            ArrowProj* proj; RF::RiftState* st;
            ArrowContactCB(ArrowProj* p, RF::RiftState* s) : proj(p), st(s) {}

            bool needsCollision(btBroadphaseProxy* proxy0) const override {
                if (!btCollisionWorld::ContactResultCallback::needsCollision(proxy0))
                    return false;
                const btCollisionObject* co = static_cast<const btCollisionObject*>(proxy0->m_clientObject);
                if (!co) return false;

                const int u = co->getUserIndex();
                // Skip non-entities (terrain/statics/ghosts) and skip owner during grace.
                if (u == 0) return false;
                if (proj->ignoreOwnerFor > 0.0f && u == (int)proj->owner) return false;
                return true;
            }

            btScalar addSingleResult(btManifoldPoint& cp,
                const btCollisionObjectWrapper* col0, int, int,
                const btCollisionObjectWrapper* col1, int, int) override
            {
                const btCollisionObject* other =
                    (col0->getCollisionObject() == proj->body) ? col1->getCollisionObject() : col0->getCollisionObject();
                const int u = other ? other->getUserIndex() : 0;
                if (u == 0) return 0;

                RF::EntityID tgt = eid_from_u32((uint32_t)u);
                const bool wasAlive = st->is_alive(tgt);
                st->apply_damage(tgt, eid_from_u32(proj->owner), 50);   // BOW = 50
                if (wasAlive && !st->is_alive(tgt)) {
                    // If you want ranged XP credit, call your award helper here:
                    // on_kill_award_xp(eid_from_u32(proj->owner), tgt, /*isRanged=*/true);
                }

                // stick at contact (as before)
                btTransform t = proj->body->getWorldTransform();
                t.setOrigin(cp.m_positionWorldOnB);
                proj->body->setWorldTransform(t);
                proj->body->setInterpolationWorldTransform(t);
                proj->body->setLinearVelocity(btVector3(0, 0, 0));
                proj->body->setAngularVelocity(btVector3(0, 0, 0));
                proj->body->setMassProps(0, btVector3(0, 0, 0));
                proj->body->setCollisionFlags(proj->body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT);
                proj->stuck = true;
                proj->alive = false;

                std::cout << "[bow] hit user=" << u << " dmg=50 owner=" << proj->owner << "\n";
                return 1;
            }
        };

        RF::EntityID fire_arrow_projectile(
            RF::EntityID shooter,
            const btVector3& origin,
            const btVector3& dir_norm,
            float speed_mps = 55.0f,
            float ttl_sec = 5.0f,
            float radius_m = 0.03f)
        {
            const uint32_t shooterU = eid_u32(shooter);
            if (proj_counts_[shooterU] >= max_proj_per_owner_) return RF::EntityID{};

            // RF entity in WORLD coords (projectile id)
            RF::MonsterCreateParams mp{};
            mp.archetype_id = RF::EntityFlags{ 7 };
            mp.level = 1;
            mp.initial_transform = RF::Transform{ (float)origin.x(), (float)origin.y(), (float)origin.z(), 0.0f };
            RF::EntityID proj = state_.create_monster(mp);
            RFNet::tag_projectile(proj);
            ids_.push_back(proj);
            aoi_.on_spawn(eid_u32(proj), (float)origin.x(), (float)origin.y());

            // Choose tile by WORLD, create dynamic sphere in that tile's LOCAL space
            auto& T = world_.ensureTileAtWorld((float)origin.x(), (float)origin.y());
            btDynamicsWorld* w = T.world.raw();

            btCollisionShape* shape = new btSphereShape(radius_m);
            btTransform tf; tf.setIdentity(); tf.setOrigin(origin - T.anchor);
            const btScalar mass = btScalar(0.08f);
            btVector3 inertia(0, 0, 0); shape->calculateLocalInertia(mass, inertia);
            auto* ms = new btDefaultMotionState(tf);
            btRigidBody::btRigidBodyConstructionInfo ci(mass, ms, shape, inertia);
            btRigidBody* rb = new btRigidBody(ci);

            rb->setUserIndex((int)eid_u32(proj));
            rb->setActivationState(DISABLE_DEACTIVATION);
            rb->setFriction(0.6f);
            rb->setRestitution(0.05f);
            rb->setDamping(0.0f, 0.0f);
            rb->setAngularFactor(btVector3(0, 0, 0));
            rb->setCcdSweptSphereRadius(radius_m * btScalar(0.9f));
            rb->setCcdMotionThreshold(radius_m * btScalar(0.5f));
            rb->setLinearVelocity(dir_norm * speed_mps);

            w->addRigidBody(rb, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);

            // Ignore shooter initially
            if (TileSim* S = tile_of_eid(shooterU)) {
                if (btRigidBody* srb = find_rb_in_tile(*S, shooterU)) {
                    rb->setIgnoreCollisionCheck(srb, true);
                }
            }

            ArrowProj ap{};
            ap.eid = proj; ap.body = rb; ap.ttl = ttl_sec; ap.owner = shooterU;
            ap.ignoreOwnerFor = 0.09f;
#if RFS_USE_SHARDWORLD
            ap.ix = T.ix; ap.iz = T.iz;
#endif
            arrows_.emplace(eid_u32(proj), ap);
            proj_counts_[shooterU] += 1;

            return proj;
        }


#if RFS_USE_SHARDWORLD
        void tick_arrows(float dt)
        {
            std::vector<uint32_t> deadIds;
            std::vector<uint32_t> deadOwners;

            const float cell = world_.cellMeters();
            const float safe = (cell * 0.5f) - world_.haloMeters();

            for (auto& kv : arrows_) {
                const uint32_t id = kv.first;
                ArrowProj& ap = kv.second;
                if (!ap.body) { deadIds.push_back(id); deadOwners.push_back(ap.owner); continue; }

                // owner grace decay
                if (ap.ignoreOwnerFor > 0.0f) {
                    ap.ignoreOwnerFor = std::max(0.0f, ap.ignoreOwnerFor - dt);
                    if (ap.ignoreOwnerFor == 0.0f) {
                        if (TileSim* S = tile_of_eid(ap.owner)) {
                            if (btRigidBody* srb = find_rb_in_tile(*S, ap.owner)) {
                                ap.body->setIgnoreCollisionCheck(srb, false);
                            }
                        }
                    }
                }

                // Current tile by remembered indices (fallback to ensure by world position if needed)
                TileSim* pT = world_.tileOfEid(id);
                TileSim& T = pT ? *pT : world_.ensureTile(ap.ix, ap.iz);
                btDynamicsWorld* w = T.world.raw();

                // Contact probe (only if not stuck)
                if (!ap.stuck) {
                    struct ArrowContactCB : public btCollisionWorld::ContactResultCallback {
                        ArrowProj* proj; RF::RiftState* st;
                        ArrowContactCB(ArrowProj* p, RF::RiftState* s) : proj(p), st(s) {}
                        bool needsCollision(btBroadphaseProxy* proxy0) const override {
                            if (!btCollisionWorld::ContactResultCallback::needsCollision(proxy0)) return false;
                            const btCollisionObject* co = static_cast<const btCollisionObject*>(proxy0->m_clientObject);
                            if (!co) return false;
                            const int u = co->getUserIndex();
                            if (u == 0) return false;
                            if (proj->ignoreOwnerFor > 0.0f && u == (int)proj->owner) return false;
                            return true;
                        }
                        btScalar addSingleResult(btManifoldPoint& cp,
                            const btCollisionObjectWrapper* col0, int, int,
                            const btCollisionObjectWrapper* col1, int, int) override
                        {
                            const btCollisionObject* other =
                                (col0->getCollisionObject() == proj->body) ? col1->getCollisionObject() : col0->getCollisionObject();
                            const int u = other ? other->getUserIndex() : 0;
                            if (u == 0) return 0;

                            RF::EntityID tgt = eid_from_u32((uint32_t)u);
                            const bool wasAlive = st->is_alive(tgt);
                            st->apply_damage(tgt, eid_from_u32(proj->owner), 50);
                            if (wasAlive && !st->is_alive(tgt)) {
                                // xp awarded in kill path
                            }

                            // stick at contact
                            btTransform t = proj->body->getWorldTransform();
                            t.setOrigin(cp.m_positionWorldOnB);
                            proj->body->setWorldTransform(t);
                            proj->body->setInterpolationWorldTransform(t);
                            proj->body->setLinearVelocity(btVector3(0, 0, 0));
                            proj->body->setAngularVelocity(btVector3(0, 0, 0));
                            proj->body->setMassProps(0, btVector3(0, 0, 0));
                            proj->body->setCollisionFlags(proj->body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT);
                            proj->stuck = true;
                            proj->alive = false;
                            return 1;
                        }
                    } cb(&ap, &state_);
                    w->contactTest(ap.body, cb);
                }

                // Migration by WORLD position
                const btVector3 oL = ap.body->getWorldTransform().getOrigin();
                const btVector3 oW = oL + T.anchor;
                const bool outX = (oL.x() < -safe || oL.x() > safe);
                const bool outY = (oL.y() < -safe || oL.y() > safe);
                if (outX || outY) {
                    auto& B = world_.ensureTileAtWorld((float)oW.x(), (float)oW.y());
                    if (&B != &T) {
                        // detach from old
                        w->removeRigidBody(ap.body);
                        // rebase into B local
                        btTransform tf = ap.body->getWorldTransform();
                        tf.setOrigin(oW - B.anchor);
                        ap.body->setWorldTransform(tf);
                        ap.body->setInterpolationWorldTransform(tf);
                        ap.body->activate(true);
                        // attach to new
                        B.world.raw()->addRigidBody(ap.body, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);
                        ap.ix = B.ix; ap.iz = B.iz;
                    }
                }

                ap.ttl -= dt;
                if (!ap.alive || ap.ttl <= 0.0f) {
                    aoi_.on_despawn(id);
                    // remove body from its current tile (by eid map or indices)
                    if (TileSim* Ct = world_.tileOfEid(id)) {
                        Ct->world.raw()->removeRigidBody(ap.body);
                    }
                    else {
                        TileSim& Ct2 = world_.ensureTile(ap.ix, ap.iz);
                        Ct2.world.raw()->removeRigidBody(ap.body);
                    }
                    if (btMotionState* ms = ap.body->getMotionState()) delete ms;
                    if (btCollisionShape* sh = ap.body->getCollisionShape()) delete sh;
                    delete ap.body;
                    ap.body = nullptr;

                    state_.destroy_entity(eid_from_u32(id));
                    RFNet::untag_projectile(eid_from_u32(id));
                    deadIds.push_back(id);
                    deadOwners.push_back(ap.owner);
                }
            }

            for (uint32_t id : deadIds) arrows_.erase(id);
            for (uint32_t owner : deadOwners) {
                auto it = proj_counts_.find(owner);
                if (it != proj_counts_.end() && it->second > 0) --(it->second);
            }
        }
#else
        // (keep your legacy tick_arrows(...) here)
#endif




        // ---- helpers
        static uint64_t SecToTicks(double s, uint32_t dt_us) {
            const uint64_t us = (uint64_t)std::llround(s * 1'000'000.0);
            return (us + dt_us - 1) / dt_us;
        }

        void schedule_lifespan(RF::EntityID id, float seconds) {
            if (seconds <= 0) return;
            life_.push_back(TimedLife{ current_tick_ + SecToTicks(seconds, clock_.dt_us()), id });
        }

        void spawn_one_monster(const Wave& w, float ox, float oy) {
            RF::MonsterCreateParams mp{};
            mp.archetype_id = w.archetype;
            // drop “near” (pos.x,pos.y) plus offset
            const float x = w.pos.x + ox;
            const float y = w.pos.y + oy;
            const float z = ComputeSpawnZ(x, y);

            mp.initial_transform = RF::Transform{ x, y, z, 0.0f };
            mp.level = 1;


            RF::EntityID id = state_.create_monster(mp);
            ids_.push_back(id);
            spawn_physics_for(id, mp.initial_transform);
#if !defined(NDEBUG)
            if (auto* Tchk = tile_of_eid(eid_u32(id))) {
                if (auto* Rchk = find_rb_in_tile(*Tchk, eid_u32(id))) {
                    assert(Rchk->getUserIndex() == (int)eid_u32(id) && "UserIndex not set on dynamic capsule!");
                }
            }
#endif

            register_npc(id, w.aiPreset);

            // optional: tag for later despawn
            if (!w.tag.empty()) api_.tagAdd(w.tag.c_str(), id);
            // team is unused by state here; keep for future if you add team component
        }

        void tick_waves() {
            if (waves_.empty()) return;
            const uint64_t now = current_tick_;

            for (auto it = waves_.begin(); it != waves_.end(); ) {
                Wave& w = it->second;
                if (w.burstsLeft == 0) {
                    it = waves_.erase(it);
                    continue;
                }
                if (now >= w.nextTick) {
                    // spawn 'count' units spread in a disc of radius w.radius
                    for (uint32_t i = 0; i < w.count; ++i) {
                        float ang = float(i) * 6.2831853f / std::max(1u, w.count);
                        float r = (w.radius <= 0.f) ? 0.f : (0.35f + 0.65f * float(i % 3) / 2.f) * w.radius;
                        float ox = r * std::cos(ang);
                        float oy = r * std::sin(ang);
                        spawn_one_monster(w, ox, oy);
                    }
                    --w.burstsLeft;
                    w.nextTick = now + SecToTicks(w.intervalSec, clock_.dt_us());
                }
                ++it;
            }
        }

        void drain_and_apply_commands() {
            // move out quickly
            std::deque<riftcmd::Command> q;
            {
                std::lock_guard<std::mutex> lk(cmd_mtx_);
                q.swap(cmd_q_);
            }
            // apply
            for (const auto& c : q) {
                using Op = riftcmd::Op;
                switch (c.op) {
                case Op::Spawn: {
                    // spawn N at/near position
                    Wave w{};
                    w.tag = c.spawn.tag;
                    w.archetype = c.spawn.archetype;
                    w.pos = { c.spawn.pos.x, c.spawn.pos.y, c.spawn.pos.z };
                    w.radius = c.spawn.radius;
                    w.team = c.spawn.team;
                    w.aiPreset = c.spawn.aiPreset;
                    w.count = std::max<uint32_t>(1, c.spawn.count);
                    w.intervalSec = 0.0f;
                    w.burstsLeft = 1;
                    w.nextTick = current_tick_;
                    // do one immediate burst
                    waves_["__one_shot__" + std::to_string(current_tick_)] = w;
                    // lifespan?
                    // we’ll schedule individually after spawn; quick path: just remember desired life
                    // handled implicitly if you later extend spawn_one_monster to call schedule_lifespan
                    if (c.spawn.lifespanSec > 0) {
                        // we don't know the IDs yet, so after this frame it's fine—lightweight approach:
                        // you can omit per-spawn lifespan for one-shot; or keep a small TODO if needed
                    }
                    std::cout << "[cmd] spawn count=" << w.count << " tag='" << w.tag << "'\n";
                    break;
                }

                case Op::Despawn: {
                    // by tag
                    if (!c.despawn.tag.empty()) {
                        std::vector<RF::EntityID> ids;
                        api_.tagCollect(c.despawn.tag.c_str(), ids);
                        for (auto id : ids) destroy_entity(id);
                        // clear tag index
                        for (auto id : ids) api_.tagRemove(c.despawn.tag.c_str(), id);
                        std::cout << "[cmd] despawn tag='" << c.despawn.tag << "' n=" << ids.size() << "\n";
                    }
                    // by explicit IDs
                    for (auto id : c.despawn.ids) {
                        destroy_entity(id);
                    }
                    break;
                }

                case Op::KillAll: {
                    // remove everything except player-entities (keep owned_)
                    std::unordered_set<uint32_t> keep;
                    for (auto& kv : owned_) {
                        for (auto id : kv.second) keep.insert(eid_u32(id));
                    }
                    std::vector<RF::EntityID> toKill;
                    state_.for_each_entity([&](RF::EntityID e) {
                        if (!keep.count(eid_u32(e))) toKill.push_back(e);
                        });
                    for (auto id : toKill) destroy_entity(id);
                    std::cout << "[cmd] killall n=" << toKill.size() << "\n";
                    break;
                }

                case Op::Teleport: {
                    RF::EntityID id = c.teleport.id;
                    RiftAPI::Vec3 p{ c.teleport.pos.x, c.teleport.pos.y, c.teleport.pos.z };
                    float yaw = c.teleport.yaw;
                    api_.teleport(id, p, yaw);
                    std::cout << "[cmd] teleport id=" << eid_u32(id) << " -> (" << p.x << "," << p.y << "," << p.z << ")\n";
                    break;
                }

                case Op::WaveStart: {
                    Wave w{};
                    w.tag = c.waveStart.tag;
                    w.archetype = c.waveStart.archetype;
                    w.pos = { c.waveStart.pos.x, c.waveStart.pos.y, c.waveStart.pos.z };
                    w.radius = c.waveStart.radius;
                    w.team = c.waveStart.team;
                    w.aiPreset = c.waveStart.aiPreset;
                    w.count = std::max<uint32_t>(1, c.waveStart.count);
                    w.intervalSec = (c.waveStart.intervalSec > 0.f) ? c.waveStart.intervalSec : 3.f;
                    w.burstsLeft = std::max<uint32_t>(1, c.waveStart.bursts);
                    w.nextTick = current_tick_;
                    waves_[w.tag.empty() ? std::string{ "__wave" } : w.tag] = w;
                    std::cout << "[cmd] wave_start tag='" << w.tag << "' count=" << w.count
                        << " bursts=" << w.burstsLeft << " every=" << w.intervalSec << "s\n";
                    break;
                }

                case Op::WaveStop: {
                    const std::string k = c.waveStart.tag.empty() ? std::string{ "__wave" } : c.waveStart.tag;
                    auto n = waves_.erase(k);
                    std::cout << "[cmd] wave_stop tag='" << k << "' removed=" << n << "\n";
                    break;
                }
                }
            }
        }

        struct InputState {
            float strafe{ 0 }, forward{ 0 }, yawRate{ 0 };
            float inactive_s{ 999.f };
            bool  sprint{ false };
            Shared::Vec3 camF{ 0,0,0 };
        };

        void apply_input(RF::EntityID eid, float strafe, float forward, float yawRate) {
            const uint32_t key = eid_u32(eid);
            auto& st = input_[key];
            st.strafe = std::clamp(strafe, -1.f, 1.f);
            st.forward = std::clamp(forward, -1.f, 1.f);
            st.yawRate = yawRate;
            st.inactive_s = 0.0f;
        }

    #if RF_FAST_INPUT_DECODE
        bool try_handle_inputs_fast(const std::vector<uint8_t>& bytes, RiftNetTransport::ConnId conn) {
            using K = RWire::Kind;
            if (bytes.size() < 8) return false;
            const auto H = rf_parse_hdr_3field(bytes.data(), bytes.size());
            if (!H.ok || H.ver != RWire::kVersion) return false;

            if (H.kind != (uint16_t)K::C2S_MovementInput && H.kind != (uint16_t)K::C2S_TurnIntent)
                return false;

            auto it = owned_.find(conn);
            if (it == owned_.end() || it->second.empty()) return true;
            const RF::EntityID eid = it->second.front();

            static uint64_t lastLogNs = 0;

            if (H.kind == (uint16_t)K::C2S_MovementInput) {
                if (H.len < (8 + 4 + 12 + 12 + 4)) return true;

                const float local_x = rf_lef32(H.body + 8 + 4 + 0);
                const float local_y = rf_lef32(H.body + 8 + 4 + 4);

                // Optional trailing flags (bit 0 = sprint). Back-compat if absent.
                bool sprint = false;
                if (H.len >= (8 + 4 + 12 + 12 + 4 + 1)) {
                    const uint8_t flags = *(H.body + (8 + 4 + 12 + 12 + 4));
                    sprint = rf_test_flag(flags, MF_SPRINT);
                }
                // Read aim_direction vec3 (immediately follows localDir in your body layout)
                const float aim_x = rf_lef32(H.body + 8 + 4 + 12 + 0);
                const float aim_y = rf_lef32(H.body + 8 + 4 + 12 + 4);
                const float aim_z = rf_lef32(H.body + 8 + 4 + 12 + 8);
                {
                    const uint32_t key2 = eid_u32(eid);
                    auto& st2 = input_[key2];
                    // keep horizontal projection; normalize
                    float ax = aim_x, ay = aim_y;
                    const float l2 = ax * ax + ay * ay;
                    if (l2 > 1e-8f) {
                        const float inv = 1.0f / std::sqrt(l2);
                        st2.camF.x = ax * inv; st2.camF.y = ay * inv; st2.camF.z = 0.0f;
                    }
                }

                apply_input(eid, local_x, local_y, 0.0f);

                // Stash sprint bit on the same InputState we just touched
                {
                    const uint32_t key = eid_u32(eid);
                    auto itIS = input_.find(key);
                    if (itIS != input_.end()) {
                        itIS->second.sprint = sprint;
                        itIS->second.inactive_s = 0.0f;
                    }
                }

                if (abilities_) abilities_->on_rift_dir_intent(conn, Shared::Vec3{ local_x, local_y, 0.0f });
                {
                    const uint32_t id = eid_u32(eid);
                    if (btDynamicsWorld* w_local = world_for_eid(id)) {
                        if (TileSim* T_local = tile_of_eid(id)) {
                            if (btRigidBody* rb = find_rb_in_tile(*T_local, id)) rb->activate(true);
                        }
                    }
                }
                return true;
            }

            if (H.kind == (uint16_t)K::C2S_TurnIntent) {
#if !RF_CAM_FACE_MOUSE
                // (your existing yawRate integration remains here)
                if (H.len < 12) return true;
                const float delta_deg = rf_lef32(H.body + 8);
                const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;
                float yawRate = (delta_deg * 3.14159265f / 180.0f) / std::max(dt_s, 1e-6f);
                const uint32_t key = eid_u32(eid);
                auto itIS = input_.find(key);
                if (itIS != input_.end() && itIS->second.sprint) yawRate *= RFK::SPRINT_YAW_SCALE;
                apply_input(eid, 0.0f, 0.0f, yawRate);
#endif
                return true;
            }


            return false;
        }
    #endif

        RF::EntityID it_or_first_owned(RiftNetTransport::ConnId conn) const {
            auto it = owned_.find(conn);
            if (it == owned_.end() || it->second.empty()) return RF::EntityID{};
            return it->second[0];
        }
#if !RFS_USE_SHARDWORLD

        void spawn_physics_for(RF::EntityID eid, const RF::Transform& t) {
            // choose tile by WORLD XY
            TileSim& T = ensure_tile_at_world(t.px, t.py);
            auto* w = T.world.raw();

            // Create capsule at LOCAL coords (world - anchor)
            const float radius = 0.75f, height = 1.5f;
            RFPhys::float3 p{ t.px - (float)T.anchor.x(), t.py - (float)T.anchor.y(), t.pz };
            RFPhys::quat q{}; q.w = 1.0f;

            T.world.addCapsule(eid_u32(eid), radius, height, p, q,
                /*mass*/1.0f,
                /*group*/ btBroadphaseProxy::CharacterFilter,
                /*mask*/  btBroadphaseProxy::AllFilter,
                /*ccd*/false);

            if (btRigidBody* rb = find_rb_in_tile(T, eid_u32(eid))) {
                rb->setUserIndex((int)eid_u32(eid));
                SnapCapsuleToGround(w, rb);
            }

            // AOI + membership + map
            if (RF::Transform t0{}; state_.get_transform(eid, t0)) {
                aoi_.on_spawn(eid_u32(eid), t0.px, t0.py);
            }
            T.entities.insert(eid_u32(eid));
            grid_.where[eid_u32(eid)] = SimGrid::key(T.ix, T.iz);

            input_.erase(eid_u32(eid));
        }
#endif

        

        float ComputeSpawnZ(float x, float y) {
            btDynamicsWorld* w = world_for_pos(x, y);
            if (!w) return CapsuleCenterOffset();
#if RFS_USE_SHARDWORLD
            auto& T = world_.ensureTileAtWorld(x, y);
            float z = CapsuleCenterOffset();
            if (SweepCapsuleDown(w,
                x - static_cast<float>(T.anchor.x()),
                y - static_cast<float>(T.anchor.y()),
                z)) {
                return z;
            }
            return CapsuleCenterOffset();
#else
            float z = CapsuleCenterOffset();
            if (SweepCapsuleDown(w,
                x - static_cast<float>(ensure_tile_at_world(x, y).anchor.x()),
                y - static_cast<float>(ensure_tile_at_world(x, y).anchor.y()),
                z)) {
                return z;
            }
            return CapsuleCenterOffset();
#endif
        }

        bool pick_xy_over_terrain(float& outX, float& outY, float& outSearchRadius) {
#if RFS_USE_SHARDWORLD
            auto& T = world_.ensureTileAtWorld(0.0f, 0.0f);
            outX = static_cast<float>(T.anchor.x());
            outY = static_cast<float>(T.anchor.y());
            outSearchRadius = RFK::AOI_CELL_M * 0.5f;
            return true;
#else
            if (grid_.tiles.empty()) { outX = 0.0f; outY = 0.0f; outSearchRadius = 50.0f; return true; }
            const auto& kv = *grid_.tiles.begin();
            const TileSim& T = *kv.second;
            outX = static_cast<float>(T.anchor.x());
            outY = static_cast<float>(T.anchor.y());
            outSearchRadius = grid_.Cell * 0.5f;
            return true;
#endif
        }



        RF::EntityID spawn_player_for(RiftNetTransport::ConnId conn, uint64_t charId) {
            // default safe probe
            float sx = 0.0f, sy = RFK::TOPDOWN_PLANE_Y, searchR = 50.0f;
            (void)pick_xy_over_terrain(sx, sy, searchR);

            RF::Transform tSpawn{};
            tSpawn.px = sx; tSpawn.py = sy; tSpawn.pz = ComputeSpawnZ(sx, sy); tSpawn.yaw = 0.0f;

            // Try DB last pos
            if (charId) {
                DB::CharPos cp{};
                if (DB::getCharacterLastPos((int64_t)charId, cp)) {
                    tSpawn.px = cp.x; tSpawn.py = cp.y; tSpawn.pz = cp.z; tSpawn.yaw = cp.yaw;
                    // Optionally validate against terrain
                    tSpawn.pz = ComputeSpawnZ(tSpawn.px, tSpawn.py);
                }
            }

            RF::PlayerCreateParams pp{};
            pp.owner_id = RF::ClientID{ (uint32_t)conn };
            pp.initial_transform = tSpawn;

            RF::EntityID id = state_.create_player(pp);
            spawn_physics_for(id, pp.initial_transform);
#if !defined(NDEBUG)
            if (auto* Tchk = tile_of_eid(eid_u32(id))) {
                if (auto* Rchk = find_rb_in_tile(*Tchk, eid_u32(id))) {
                    assert(Rchk->getUserIndex() == (int)eid_u32(id) && "UserIndex not set on dynamic capsule!");
                }
            }
#endif

            owned_[conn] = { id };
            api_.tagAdd("player", id);
            return id;
        }

        void destroy_entity(RF::EntityID id) {
            const uint32_t u = eid_u32(id);

#if RFS_USE_SHARDWORLD
            world_.aoiOnDespawn(u);
            RFNet::untag_projectile(id);
            world_.removeBody(u);
#else
            // existing remove path (unchanged)
            aoi_.on_despawn(u);
            RFNet::untag_projectile(id);
            if (TileSim* T = tile_of_eid(u)) {
                if (btRigidBody* rb = find_rb_in_tile(*T, u)) {
                    T->world.raw()->removeRigidBody(rb);
                    if (btMotionState* ms = rb->getMotionState()) delete ms;
                    if (btCollisionShape* sh = rb->getCollisionShape()) delete sh;
                    delete rb;
                }
                T->entities.erase(u);
                grid_.where.erase(u);
            }
#endif

            // the rest (ECS/tag/input cleanup) stays exactly as-is
            api_.tagRemove("player", id);
            api_.tagRemove("ai_minion", id);
            api_.tagRemove("ai_boss", id);
            api_.tagRemove("ai_wanderer", id);
            state_.destroy_entity(id);
            state_.flush_destruction_queue();
            auto it = std::find_if(ids_.begin(), ids_.end(), [&](const RF::EntityID& e) { return eid_u32(e) == u; });
            if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
            input_.erase(u);
        }



        void handle_conn_events() {
            std::vector<RiftNetTransport::ConnEvent> ces;
            net_.drain_conn_events(ces);

            for (const auto& ev : ces) {
                if (ev.type == RiftNetTransport::ConnEvent::Connect) {
                    const auto c = ev.conn;

                    // ---- Connect: no spawn here ----
                    // We’ll wait for C2S_SessionToken to validate and then:
                    //   validateSessionGUID -> getOrCreateCharacter -> spawn_player_for(conn,charId)
                    //   seed_inventory_for(conn) -> send_progress_hud -> S2C_JoinSuccess
                    //
                    // Clean any stale per-conn state (paranoia).
                    owned_[c].clear();
                    inventories_.erase(c);
                    // Optional: clear any provisional char mapping.
                    conn2char_.erase(c);
                    shard_.on_connect(c);
                    std::cout << "[conn] connect event (conn=" << c << "), awaiting SessionToken...\n";
                }
                else { // Disconnect
                    const auto c = ev.conn;
                    shard_.on_disconnect(c);
                    // Resolve character id (if any was established after token)
                    uint64_t cid = 0;
                    if (auto it = conn2char_.find(c); it != conn2char_.end()) cid = it->second;

                    // ---- Save LAST POSE (before we destroy entities) ----
                    if (cid) {
                        auto itOwn = owned_.find(c);
                        if (itOwn != owned_.end() && !itOwn->second.empty()) {
                            RF::Transform tp{};
                            if (state_.get_transform(itOwn->second.front(), tp)) {
                                DB::CharPos cp{ tp.px, tp.py, tp.pz, tp.yaw, /*shard*/ 0 };
                                (void)DB::setCharacterLastPos((int64_t)cid, cp);
                            }
                        }
                    }

                    // ---- Save progression/quests snapshot (best-effort) ----
                    if (cid) {
                        const AscCharState& ds = ascension_.ofChar(cid);

                        DB::AscSnapshot snap{};
                        snap.cl = ds.cl; snap.cx = ds.cx;
                        snap.rl = ds.rl; snap.rx = ds.rx;
                        for (auto& kv : ds.nodes) {
                            if (kv.second.rank) snap.nodes[kv.first] = kv.second.rank;
                        }

                        std::vector<DB::QuestRow> qs;
                        if (auto itq = quests_.find(cid); itq != quests_.end()) {
                            for (const auto& q : itq->second) {
                                qs.push_back({ (int)q.id, (int)q.cur, q.done });
                            }
                        }

                        const uint8_t* rv = nullptr;
                        if (auto irv = rowver_.find(cid); irv != rowver_.end()) rv = irv->second.data();

                        std::array<uint8_t, 8> newRv{};
                        (void)DB::saveCharacterJson((int64_t)cid, snap, qs, rv, &newRv);
                        rowver_[cid] = newRv;
                        dirty_[cid] = false;
                    }

                    // ---- Cleanup entities & per-conn state ----
                    if (auto it = owned_.find(c); it != owned_.end()) {
                        for (auto id : it->second) destroy_entity(id);
                        owned_.erase(it);
                    }
                    inventories_.erase(c);

                    // Clear character-side maps (optional; keeps memory tidy)
                    if (cid) {
                        ascension_.chars.erase(cid);
                        quests_.erase(cid);
                        rowver_.erase(cid);
                        dirty_.erase(cid);
                    }
                    conn2char_.erase(c);
                    conn2user_.erase(c);
                    std::cout << "[conn] cleanup (conn=" << c << ")\n";
                }
            }
        }


        bool test_melee_capsule_sweep(RF::EntityID eid, float range_m /*=3.5f*/)
        {
            const uint32_t selfU = eid_u32(eid);

            // Resolve tile + body
            TileSim* T0 = tile_of_eid(selfU);                 // ShardWorld tile holding the body
            if (!T0) return false;
            btRigidBody* rb0 = find_rb_in_tile(*T0, selfU);   // the player's capsule body
            if (!rb0) return false;

            // Capsule we sweep with
            constexpr btScalar kRadius = 0.75f;
            constexpr btScalar kHalfCyl = 0.75f;
            constexpr btScalar kHover = 1.10f;     // lift off the ground a bit
            constexpr btScalar kBackstep = 0.20f;     // start slightly behind
            constexpr float    kEps = 1e-3f;     // small fraction epsilon

            btCapsuleShapeZ capsule(kRadius, 2.0f * kHalfCyl);
            capsule.setMargin(btScalar(0.0));

            // Player forward (WORLD basis uses forward = (-sin(yaw), +cos(yaw)))
            RF::Transform me{};
            if (!state_.get_transform(eid, me)) return false;
            const btVector3 fwd(-std::sin(me.yaw), std::cos(me.yaw), 0.0f);
            const btVector3 dir = fwd.fuzzyZero() ? btVector3(0, 1, 0) : fwd.normalized();

            // Start position in WORLD
            const btTransform cur0 = rb0->getWorldTransform();     // LOCAL (tile) transform
            const btVector3   startL0 = cur0.getOrigin() + btVector3(0, 0, kHover);
            const btVector3   startW = startL0 + T0->anchor;      // WORLD coordinates

            // 30° fan: center and ±15°
            const float DEG = 3.14159265f / 180.0f;
            const float fanAngles[3] = { 0.0f, +15.0f * DEG, -15.0f * DEG };
            auto rotZ = [](const btVector3& v, float a)->btVector3 {
                const float c = std::cos(a), s = std::sin(a);
                return btVector3(c * v.x() - s * v.y(), s * v.x() + c * v.y(), v.z());
                };

            // Helper to apply damage once we have a hit "user index"
            auto applyDamageTo = [&](int userIdx)->bool {
                if (userIdx == 0 || userIdx == (int)selfU) return false;
                constexpr int kDamage = 35;
                RF::EntityID tgt = eid_from_u32((uint32_t)userIdx);
                const bool wasAlive = state_.is_alive(tgt);
                if (!wasAlive) return false;
                state_.apply_damage(tgt, eid, kDamage);
                if (wasAlive && !state_.is_alive(tgt)) on_kill_award_xp(eid, tgt, /*isRanged=*/false);
                return true;
                };

            // Sweep a WORLD segment across every tile it crosses: build LOCAL transforms per tile
            auto try_segment_world = [&](const btVector3& segFromW, const btVector3& segToW)->int {
                // sample points along the segment to collect distinct tiles (from/mids/end)
                const btVector3 ptsW[5] = {
                    segFromW,
                    segFromW.lerp(segToW, btScalar(0.25)),
                    segFromW.lerp(segToW, btScalar(0.50)),
                    segFromW.lerp(segToW, btScalar(0.75)),
                    segToW
                };
                TileSim* seen[12] = { nullptr }; int seenN = 0;
                auto already = [&](TileSim* T) { for (int i = 0; i < seenN; ++i) if (seen[i] == T) return true; return false; };

                for (const btVector3& pW : ptsW) {
                    TileSim& T = ensure_tile_at_world((float)pW.x(), (float)pW.y());
                    if (already(&T)) continue;

                    // WORLD -> LOCAL for this tile
                    const btVector3 aL = segFromW - T.anchor;
                    const btVector3 bL = segToW - T.anchor;

                    btTransform fromL, toL; fromL.setIdentity(); toL.setIdentity();
                    fromL.setOrigin(aL);
                    toL.setOrigin(bL);

                    IgnoreSelfSweep cb(fromL.getOrigin(), toL.getOrigin(), (int)selfU);
                    cb.m_collisionFilterMask = 0xFFFF; // permissive; we skip self via IgnoreSelfSweep

                    T.world.raw()->convexSweepTest(static_cast<const btConvexShape*>(&capsule), fromL, toL, cb);
                    if (cb.hasHit()) {
                        if (const btCollisionObject* co = cb.m_hitCollisionObject) {
                            const int hitUser = co->getUserIndex();
                            if (hitUser != 0 && hitUser != (int)selfU)
                                return hitUser;
                        }
                    }

                    if (seenN < 12) seen[seenN++] = &T;
                }
                return 0;
                };

            // Fan segments in WORLD, then sweep per-tile
            for (float a : fanAngles) {
                const btVector3 dFan = rotZ(dir, a).normalized();
                const btVector3 segFromW = startW - dFan * kBackstep;
                const btVector3 segToW = startW + dFan * (range_m + kBackstep);
                if (int u = try_segment_world(segFromW, segToW)) {
                    (void)applyDamageTo(u);
                    return true;
                }
            }

            std::cout << "[melee] MISS eid=" << selfU << "\n";
            return false;
        }




        bool test_projectile_raycast(RF::EntityID eid, const Shared::Vec3* aimTargetOpt, float range_m) {
            const uint32_t id = eid_u32(eid);
            TileSim* T = tile_of_eid(id); if (!T) return false;
            btDynamicsWorld* w = T->world.raw(); if (!w) return false;
            btRigidBody* rb = find_rb_in_tile(*T, id); if (!rb) return false;

            const btVector3 originL = rb->getWorldTransform().getOrigin() + btVector3(0, 0, 0.6f);
            const btVector3 originW = originL + T->anchor;

            btVector3 toL;
            if (aimTargetOpt) {
                const btVector3 toW(aimTargetOpt->x, aimTargetOpt->y, aimTargetOpt->z);
                toL = toW - T->anchor;
            }
            else {
                RF::Transform t{}; if (!state_.get_transform(eid, t)) return false;
                const btVector3 fwd(-std::sin(t.yaw), std::cos(t.yaw), 0.0f);
                toL = originL + fwd.normalized() * range_m;
            }

            IgnoreSelfRay cb(originL, toL, (int)id);
            cb.m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
            cb.m_collisionFilterMask = btBroadphaseProxy::AllFilter;
            w->rayTest(originL, toL, cb);

            const btVector3 hitL = cb.hasHit() ? cb.m_hitPointWorld : toL;
            const btVector3 endW = hitL + T->anchor;

            if (cb.hasHit()) {
                const btCollisionObject* co = cb.m_collisionObject;
                const int hitUser = co ? co->getUserIndex() : 0;
                if (hitUser != 0 && hitUser != (int)id) {
                    RF::EntityID tgt = eid_from_u32((uint32_t)hitUser);
                    const bool wasAlive = state_.is_alive(tgt);
                    state_.apply_damage(tgt, eid, 25);
                    if (wasAlive && !state_.is_alive(tgt)) {
                        on_kill_award_xp(eid, tgt, /*isRanged=*/true);
                    }
                    if (btRigidBody* hitRb = btRigidBody::upcast(const_cast<btCollisionObject*>(co))) {
                        const btVector3 dirN = (hitL - originL).normalized();
                        hitRb->applyCentralImpulse(dirN * 2.0f);
                        hitRb->activate(true);
                    }
                    std::cout << "[gun] hit user=" << hitUser << " dmg=25\n";
                }
            }

            // Visual tracer (sensor) — no grid_.where
            RF::MonsterCreateParams mp{}; mp.archetype_id = RF::EntityFlags{ 3 };
            mp.initial_transform = RF::Transform{ (float)originW.x(), (float)originW.y(), (float)originW.z(), 0.0f };
            RF::EntityID proj = state_.create_monster(mp);
            RFNet::tag_projectile(proj);
            ids_.push_back(proj);
            aoi_.on_spawn(eid_u32(proj), (float)originW.x(), (float)originW.y());

            constexpr float kTracerRadius = 0.10f, kTracerLifeSec = 0.35f;
            btCollisionShape* shp = new btSphereShape(kTracerRadius);
            btTransform tf; tf.setIdentity(); tf.setOrigin(originL);
            btVector3 inertia(0, 0, 0); shp->calculateLocalInertia(btScalar(0.05f), inertia);
            auto* ms = new btDefaultMotionState(tf);
            btRigidBody* prb = new btRigidBody(btRigidBody::btRigidBodyConstructionInfo(0.05f, ms, shp, inertia));
            prb->setUserIndex((int)eid_u32(proj));
            prb->setCollisionFlags(prb->getCollisionFlags() | btCollisionObject::CF_NO_CONTACT_RESPONSE);
            w->addRigidBody(prb, btBroadphaseProxy::SensorTrigger, btBroadphaseProxy::AllFilter);

            const btVector3 endL = endW - T->anchor;
            const btVector3 dirL = endL - originL;
            const btScalar  dist = btMax(btScalar(1e-4), dirL.length());
            prb->setLinearVelocity((dirL / dist) * btScalar(dist / kTracerLifeSec));
            prb->activate(true);

            schedule_lifespan(proj, kTracerLifeSec);
            if (!cb.hasHit()) std::cout << "[proj] MISS eid=" << id << "\n";
            return true;
        }




        bool fire_bow(RF::EntityID shooter, const Shared::Vec3* aimTargetOpt) {
            const uint32_t sid = eid_u32(shooter);
            TileSim* T = tile_of_eid(sid); if (!T) return false;
            btRigidBody* srb = find_rb_in_tile(*T, sid); if (!srb) return false;

            const btVector3 originL = srb->getWorldTransform().getOrigin() + btVector3(0, 0, 1.5f);
            const btVector3 originW = originL + T->anchor;

            btVector3 dirL;
            if (aimTargetOpt) {
                const btVector3 tgtW(aimTargetOpt->x, aimTargetOpt->y, aimTargetOpt->z);
                // make direction in LOCAL space
                dirL = (tgtW - originW).normalized();
            }
            else {
                RF::Transform t{}; if (!state_.get_transform(shooter, t)) return false;
                dirL = btVector3(-std::sin(t.yaw), std::cos(t.yaw), 0.0f).normalized();
            }
            btVector3 dirW = dirL;                 // same XY basis
            btVector3 spawnW = originW + dirW * btScalar(0.05f); // ~0.9 m forward
            (void)fire_arrow_projectile(shooter, originW, dirL, /*speed*/55.0f, /*ttl*/8.0f, /*radius*/0.03f);
            return true;
        }


        void do_riftstep_physics_and_emit(RiftNetTransport::ConnId conn, RF::EntityID eid, const C2S::RiftStepActivationMsg& m) {
            const uint32_t id = eid_u32(eid);
            btDynamicsWorld* w = world_for_eid(id); if (!w) return;
            TileSim* T_local = tile_of_eid(id);
            btRigidBody* rb = (T_local ? find_rb_in_tile(*T_local, id) : nullptr); if (!rb) return;

            RF::Transform t{}; if (!state_.get_transform(eid, t)) return;
            auto dir_from_intent = [&](C2S::RiftStepDirectionalIntent di, float yaw)->Shared::Vec3 {
                switch (di) {
                case C2S::RiftStepDirectionalIntent::Intentional_Forward:  return { -std::sinf(yaw),  std::cosf(yaw), 0.0f };
                case C2S::RiftStepDirectionalIntent::Intentional_Backward: return { std::sinf(yaw), -std::cosf(yaw), 0.0f };
                case C2S::RiftStepDirectionalIntent::Intentional_Left:     return { -std::cosf(yaw), -std::sinf(yaw), 0.0f };
                case C2S::RiftStepDirectionalIntent::Intentional_Right:    return { std::cosf(yaw),  std::sinf(yaw), 0.0f };
                default:                                                   return { std::sinf(yaw), -std::cosf(yaw), 0.0f };
                }
                };
            Shared::Vec3 dir{}; bool usedHint = false;
            if ((m.flags & RiftHandler::C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET) != 0u) {
                const float lx = m.client_hint_target.x, ly = m.client_hint_target.y; const float l2 = lx * lx + ly * ly;
                if (l2 > 1e-6f) {
                    const float invL = 1.0f / std::sqrt(l2); const float sx = lx * invL, fw = ly * invL;
                    const float c = std::cos(t.yaw), s = std::sin(t.yaw);
                    dir = { c * sx - s * fw,  s * sx + c * fw,  0.0f };
                    const float d2 = dir.x * dir.x + dir.y * dir.y; if (d2 > 1e-8f) { const float invD = 1.0f / std::sqrt(d2); dir.x *= invD; dir.y *= invD; }
                    usedHint = true;
                }
            }
            if (!usedHint) dir = dir_from_intent(m.directional_intent, t.yaw);
            const float desired = 10.0f, hover = 0.10f;
            const btVector3 start = rb->getWorldTransform().getOrigin();
            const btVector3 d(dir.x, dir.y, dir.z);
            const btVector3 targetXY = start + (d.fuzzyZero() ? btVector3(0, 1, 0) : d.normalized()) * desired;
            constexpr btScalar kRadius = 0.65f, kHalfCyl = 0.65f;
            btCapsuleShapeZ capsule(kRadius, 2.0f * kHalfCyl); capsule.setMargin(btScalar(0.0));
            btTransform tfFrom = rb->getWorldTransform(), tfTo = tfFrom;
            tfFrom.setOrigin(start + btVector3(0, 0, hover)); tfTo.setOrigin(targetXY + btVector3(0, 0, hover));
            IgnoreSelfSweep cb(tfFrom.getOrigin(), tfTo.getOrigin(), (int)eid_u32(eid)); cb.m_collisionFilterMask = 0xFFFF;
            w->convexSweepTest(static_cast<const btConvexShape*>(&capsule), tfFrom, tfTo, cb);
            btVector3 finalPosLifted = tfTo.getOrigin(); if (cb.hasHit()) { const btScalar safeFrac = btScalar(std::max(0.0f, (float)cb.m_closestHitFraction - 0.02f)); finalPosLifted = tfFrom.getOrigin().lerp(tfTo.getOrigin(), safeFrac); }
            btVector3 finalPos(finalPosLifted.x(), finalPosLifted.y(), finalPosLifted.z() - hover);
            {
                btTransform tf = rb->getWorldTransform(); tf.setOrigin(finalPos); rb->setWorldTransform(tf); rb->setInterpolationWorldTransform(tf);
                const btScalar vz = rb->getLinearVelocity().getZ(); rb->setLinearVelocity(btVector3(0, 0, vz)); rb->activate(true); SnapCapsuleToGround(w, rb);
                const btTransform& tfOut = rb->getWorldTransform(); t.px = (float)tfOut.getOrigin().x(); t.py = (float)tfOut.getOrigin().y(); t.pz = (float)tfOut.getOrigin().z(); state_.set_transform(eid, t);
            }
            S2C::S2C_RiftStep out{}; out.server_tick = static_cast<uint32_t>(current_tick_); out.instigator_entity_id = eid_u32(eid);
            out.actual_start_position = MetersToQPos3((float)start.x(), (float)start.y(), (float)start.z());
            out.calculated_target_position = MetersToQPos3((float)targetXY.x(), (float)targetXY.y(), (float)targetXY.z());
            out.actual_final_position = MetersToQPos3(t.px, t.py, t.pz);
            out.cosmetic_travel_ms = 125; out.vfx_start_tag = out.vfx_travel_tag = out.vfx_end_tag = 0;
            out.entry_effects.clear(); out.exit_effects.clear();
            std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out); net_.send_to(conn, bytes.data(), (uint32_t)bytes.size());
            std::cout << "[rift] eid=" << eid_u32(eid) << " from=(" << (float)start.x() << "," << (float)start.y() << "," << (float)start.z() << ")"
                << " to=(" << t.px << "," << t.py << "," << t.pz << ")\n";
        }

        void print_window_stats(uint64_t tick) {
            auto pct = [&](Perf::BudgetMeter& m)->std::pair<double, double> { return { m.pct_ms(0.95), m.pct_ms(0.99) }; };
            auto [p95_pump, p99_pump] = pct(budgets_.pump);
            auto [p95_disp, p99_disp] = pct(budgets_.dispatch);
            auto [p95_phys, p99_phys] = pct(budgets_.phys);
            auto [p95_snap, p99_snap] = pct(budgets_.snap);
            auto [p95_send, p99_send] = pct(budgets_.send);

            std::cout << "tick=" << tick << " last_frame_bytes=" << frame_.size() << "\n";
            std::cout << "  window=[" << cnt_.window_start_tick << ".." << tick << "]"
                << " | avg_bytes/f=" << (cnt_.snapshot_bytes / RFK::LOG_WINDOW_TICKS) << "\n";
            std::cout << "  budgets avg_ms: pump=" << budgets_.pump.avg_ms()
                << " disp=" << budgets_.dispatch.avg_ms()
                << " phys=" << budgets_.phys.avg_ms()
                << " snap=" << budgets_.snap.avg_ms()
                << " send=" << budgets_.send.avg_ms()
                << (budgets_.degrade_compression ? " | DEG:cmp" : "")
                << (budgets_.degrade_interest ? " | DEG:int" : "")
                << "\n";
            std::cout << "  p95_ms: pump=" << p95_pump
                << " disp=" << p95_disp
                << " phys=" << p95_phys
                << " snap=" << p95_snap
                << " send=" << p95_send << "\n";
            std::cout << "  p99_ms: pump=" << p99_pump
                << " disp=" << p99_disp
                << " phys=" << p99_phys
                << " snap=" << p99_snap
                << " send=" << p99_send << "\n";
        }

        void reset_window_counters(uint64_t tick) {
            cnt_.window_start_tick = tick + 1;
            cnt_.snapshot_bytes = 0;
            cnt_.snapshot_entities = 0;
        }

    private:
        // Build terrain set from env + directory scan
        bool build_terrain_from_env() {
            const char* rootEnv = std::getenv("RIFT_TERRAIN_ROOT");
            const char* resEnv = std::getenv("RIFT_TERRAIN_RES");
            const char* mpsEnv = std::getenv("RIFT_TERRAIN_MPS");
            const char* patEnv = std::getenv("RIFT_TERRAIN_PATTERN");
            const char* rngEnv = std::getenv("RIFT_TERRAIN_HEIGHTRNG");
            const char* hofEnv = std::getenv("RIFT_TERRAIN_HOFF");
            const char* prfEnv = std::getenv("RIFT_TERRAIN_PREFERRAW");

            std::string root = rootEnv ? rootEnv : "Terrains";
            int   res = resEnv ? std::max(2, atoi(resEnv)) : 4096;
            float mps = mpsEnv ? (float)atof(mpsEnv) : 1000.0f;
            std::string pattern = patEnv ? patEnv : "hm_{x}_{y}";
            float hrng = rngEnv ? (float)atof(rngEnv) : 300.0f;
            float hoff = hofEnv ? (float)atof(hofEnv) : 0.0f;
            bool  pref = prfEnv ? (atoi(prfEnv) != 0) : true;

            terrain_.Init(root, mps, res, pattern + ".png", "hm_{x}_{y}.raw", pref, hrng, hoff, 1337ull);

            std::vector<TerrainTileKey> keys = TerrainScan::FindTilesInDir(root, pattern);
            if (keys.empty()) keys.push_back({ 0,0 });

            int loaded = 0;
            for (const auto& k : keys) {
                const TerrainTile& tile = terrain_.GetOrBuild(k);
                if (tile.heights.empty()) continue;

                // derive WORLD anchor from TerrainService's own tile transform:
                // (Center each RAW32 tile at its natural world location.)
                const float wx = (float)(k.x) * (float)res * mps;
                const float wy = (float)(k.y) * (float)res * mps;

                TileSim& T = ensure_tile_at_world(wx, wy);
                auto* wTile = T.world.raw();

                // Add this tile's heightfield to its tile world (Z-up = 2)
                TerrainBulletObjects objs = terrain_.AddToBulletWorld(tile, wTile, /*upAxis*/2, /*friction*/0.9f);
                if (objs.body) { T.statics.push_back(objs.body); ++loaded; }
            }
            std::cout << "[terrain] loaded tiles=" << loaded << " (per-tile worlds)\n";
            return loaded > 0;
        }


        void enforce_terrain_filters() {
            auto* w = phys_.raw(); if (!w) return;
            for (auto& tb : terrain_bodies_) {
                btCollisionObject* obj = tb.body; if (!obj) continue;
                int flags = obj->getCollisionFlags();
                flags |= btCollisionObject::CF_STATIC_OBJECT;
                flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
                flags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
                obj->setCollisionFlags(flags);
                if (btCollisionShape* sh = obj->getCollisionShape()) { sh->setMargin(0.0f); }
                const short group = btBroadphaseProxy::StaticFilter;
                const short mask = btBroadphaseProxy::AllFilter;
                if (btRigidBody* rb = btRigidBody::upcast(obj)) { w->removeRigidBody(rb); w->addRigidBody(rb, group, mask); }
                else { w->removeCollisionObject(obj); w->addCollisionObject(obj, group, mask); }
                w->updateSingleAabb(obj);
            }
            if (!terrain_bodies_.empty()) {
                btCollisionObject* o = terrain_bodies_.front().body; auto* h = o ? o->getBroadphaseHandle() : nullptr;
                std::cout << "[terrain-filters] flags=" << (o ? o->getCollisionFlags() : -1)
                    << " group=" << (h ? h->m_collisionFilterGroup : -1)
                    << " mask=" << (h ? h->m_collisionFilterMask : -1) << "\n";
            }
        }
        void build_inventory_summary(RiftNetTransport::ConnId conn, S2C::S2C_InventorySummary& s) {
            const auto itv = inv_view_.find(conn);
            const uint8_t activeL = (itv != inv_view_.end()) ? itv->second.activeLoadout : 0;
            const bool    setB = (itv != inv_view_.end()) ? itv->second.activeSetB : false;
            s.activeLoadout = activeL;
            s.activeSetB = setB;

            // Bag rows (S2C::InvWhere::Bag)
            if (auto it = bags_.find(conn); it != bags_.end()) {
                const auto& bag = it->second.slots;
                for (const auto& opt : bag) {
                    if (!opt) continue;
                    S2C::InventoryRow r{};
                    r.iid = opt->iid;
                    r.defId = opt->defId;
                    r.where = S2C::InvWhere::Bag;
                    s.rows.push_back(r);
                }
            }

            // Armor rows (S2C::InvWhere::Armor) – we just expose slots; empty by default
            if (auto it = equips_.find(conn); it != equips_.end()) {
                const auto& eq = it->second.slots;
                for (size_t i = 0; i < eq.size(); ++i) {
                    if (!eq[i]) continue;
                    S2C::InventoryRow r{};
                    r.iid = eq[i]->iid;
                    r.defId = eq[i]->defId;
                    r.where = S2C::InvWhere::Armor;
                    r.loadoutOrSlot = static_cast<uint8_t>(i); // slot index
                    s.rows.push_back(r);
                }
            }

            // Weapon rows (S2C::InvWhere::Weapon) for both sets, both hands across loadouts
            // For Phase-2 we only fill Loadout 1 (index=1) with aMain; others empty.
            if (auto it = loadouts_.find(conn); it != loadouts_.end()) {
                const auto& L = it->second;

                auto pushW = [&](const std::optional<SimpleItem>& w, uint8_t loadoutIndex, uint8_t setAB, S2C::InvHand hand) {
                    if (!w) return;
                    S2C::InventoryRow r{};
                    r.iid = w->iid;
                    r.defId = w->defId;
                    r.where = S2C::InvWhere::Weapon;
                    r.loadoutOrSlot = loadoutIndex;  // 0..N-1
                    r.setAB = setAB;                 // 0=A, 1=B
                    r.hand = (uint8_t)hand;         // main/off
                    s.rows.push_back(r);
                    };

                // Loadout 1 (index = 1)
                pushW(L.aMain, 1, /*A*/0, S2C::InvHand::Main);
                pushW(L.aOff, 1, /*A*/0, S2C::InvHand::Off);
                pushW(L.bMain, 1, /*B*/1, S2C::InvHand::Main);
                pushW(L.bOff, 1, /*B*/1, S2C::InvHand::Off);
            }
        }

        static inline uint32_t StableDefId(const char* s) {
            return (uint32_t)std::hash<std::string>{}(std::string(s));
        }

        // RiftSyncServer Private
    private:
        RFCombat::System combat_;
        struct CombatView { RFCombat::Combatant c; bool alive{ false }; };
        std::unordered_map<uint32_t, CombatView> combatByEid_; // key = eid_u32

        RFCombat::Combatant& ensureCombatant(RF::EntityID eid) {
            const uint32_t u = eid_u32(eid);
            auto& slot = combatByEid_[u];
            slot.alive = state_.is_alive(eid);

            // Build/refresh from StatsComponent
            RF::StatsComponent sc{};
            if (state_.get_stats(eid, sc)) {
                slot.c.id = std::to_string(u);
                slot.c.name = "EID:" + std::to_string(u);
                slot.c.netId = RFNet::to_net_id(eid); // optional

                slot.c.health.max = double(sc.maxHealth);
                slot.c.health.current = std::clamp(double(sc.health), 0.0, slot.c.health.max);

                slot.c.will.max = double(sc.maxWill);
                slot.c.will.current = std::clamp(double(sc.will), 0.0, slot.c.will.max);
            }
            return slot.c;
        }

        void writeBackCombatant(RF::EntityID eid) {
            const uint32_t u = eid_u32(eid);
            auto it = combatByEid_.find(u);
            if (it == combatByEid_.end()) return;
            auto& cv = it->second;
            if (!cv.alive) return;

            RF::StatsComponent sc{};
            if (!state_.get_stats(eid, sc)) return;
            sc.health = (int32_t)std::lround(cv.c.health.current);
            sc.will = (int32_t)std::lround(cv.c.will.current);
            sc.isAlive = sc.health > 0;
            // (Assuming set_stats mutator isn’t exposed; apply_damage handles death. If you only have apply_damage, skip.)
            // If you only can write via apply_damage/spend_will, you can compute deltas and call those instead.
            // But since the bench worked with direct assignment, leave as-is if your RiftState set_stats exists; else omit.

            // If you have no setter, skip writeback & rely on applyDamage/hooks to keep stats consistent.
        }

        // Combine three 64-bit values into one seed (simple xors/rot)
        static inline uint64_t mix3(uint64_t a, uint64_t b, uint64_t c) {
            a ^= b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2);
            a ^= c + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2);
            a ^= (b << 17) ^ (c >> 23);
            return a;
        }

        // Map particle tag -> stable id; element triad -> stable id.
        // You can change the prefixes to match your materials catalog.
        static inline uint32_t StableIdForParticle(const std::string& tag) {
            // e.g. PARTICLE:SOL  (matches your particles_v1.json ids)
            const std::string sid = "PARTICLE:" + tag;
            return StableDefId(sid.c_str());
        }
        static inline uint32_t StableIdForElement(const std::string& triadId) {
            // e.g. ELEMENT:ELM_IRON (matches elements_v1.json triad ids)
            const std::string sid = "ELEMENT:" + triadId;
            return StableDefId(sid.c_str());
        }

        // Put a DropRoll into the character’s RiftBag.
        // Grid-only for now; you can later route to crafting bins, etc.
        void award_drops_to_character(uint64_t charId, const DropRoll& drop) {
            auto it = std::find_if(conn2char_.begin(), conn2char_.end(),
                [&](const auto& kv) { return kv.second == charId; });
            if (it == conn2char_.end()) {
                // If the player is offline, you could stash to DB here.
                std::cerr << "[loot] char " << charId << " offline; TODO: persist to DB.\n";
                return;
            }
            RiftNetTransport::ConnId c = it->first;
            auto itC = g_chars.find(charId);
            if (itC == g_chars.end()) return;
            auto& cs = itC->second;

            // Particles
            for (const auto& kv : drop.particles) {
                const uint32_t def = StableIdForParticle(kv.first);
                int qty = std::max(1, kv.second);
                while (qty-- > 0) {
                    uint32_t slot = 0;
                    (void)cs.bag.addToGrid(def, "drop", &slot);
                }
            }
            // Elements
            for (const auto& triad : drop.elements) {
                const uint32_t def = StableIdForElement(triad);
                uint32_t slot = 0;
                (void)cs.bag.addToGrid(def, "drop", &slot);
            }
            // Send deltas as they are produced (no flushDelta() in RiftBag)
            for (const auto& kv : drop.particles) {
                const uint32_t def = StableIdForParticle(kv.first);
                int qty = std::max(1, kv.second);
                while (qty-- > 0) {
                    uint32_t slot = 0;
                    if (auto d = cs.bag.addToGrid(def, "drop", &slot)) {
                        ServerSendDelta(net_, c, *d);
                    }
                }
            }
            for (const auto& triad : drop.elements) {
                const uint32_t def = StableIdForElement(triad);
                uint32_t slot = 0;
                if (auto d = cs.bag.addToGrid(def, "drop", &slot)) {
                    ServerSendDelta(net_, c, *d);
                }
            }

        }

        // Pick & spawn N monsters near a world point (target level with optional filters)
        void spawn_pack_near_world(
            float wx, float wy, float ringRadiusM,
            int targetLevel, uint32_t count,
            std::string_view archetypeFilter = {},
            std::string_view requireSpecies = {})
        {
            const MonsterDef* md = pick_monster_for_level(targetLevel, archetypeFilter, requireSpecies);
            if (!md) { std::cerr << "[monsters] no defs available\n"; return; }

            auto* w = phys_.raw();
            // centerpoint adjusted to terrain
            float cx = wx, cy = wy, searchR = std::max(20.0f, ringRadiusM + 10.0f);
            (void)pick_xy_over_terrain(cx, cy, searchR);

            const float R = std::max(1.0f, ringRadiusM);
            const float golden = 2.39996323f;

            std::vector<RF::EntityID> spawned;
            spawned.reserve(count);

            for (uint32_t i = 0; i < count; ++i) {
                const float t = golden * float(i + 1);
                const float r = R * std::sqrt(float(i + 1) / float(count));
                const float ox = r * std::cos(t);
                const float oy = r * std::sin(t);

                // safe ground Z
                SpawnPoint sp = FindSafeSpawn(w, cx + ox, cy + oy, std::max(searchR, 50.0f));
                RF::Transform where{ sp.x, sp.y, sp.z, 0.0f };

                spawn_monster_from_def(
                    state_, world_, *md, targetLevel, where, spawned,
                    [this](RF::EntityID id, const std::string& preset) { register_npc(id, preset); },
                    [this](RF::EntityID id, const RF::Transform& t) { spawn_physics_for(id, t); }
                );

            }
            std::cout << "[monsters] spawned " << spawned.size()
                << " x '" << md->id << "' at L" << targetLevel << " near ("
                << cx << "," << cy << ")\n";
        }

        // --- Chat anti-spam: 3 msgs/sec with 6 burst
        std::unordered_map<RiftNetTransport::ConnId, RateGate> chat_gate_;

        // Resolve display name quickly (fill on login or load from DB)
        std::unordered_map<uint64_t/*userId*/, std::string> user_display_;
        std::unordered_map<uint64_t/*charId*/, std::string> char_display_;

        // Helper: pack + send one chat line
        void send_chat_to(RiftNetTransport::ConnId conn, const S2C::S2C_ChatMessage& m) {
            std::vector<uint8_t> b; RiftHandler::Pack(b, m);
            net_.send_to(conn, b.data(), (uint32_t)b.size());
        }

        // Find recipients by channel
        void route_chat(RiftNetTransport::ConnId fromConn,
            const C2S::ChatSendMsg& in)
        {
            // Build the outbound envelope once
            S2C::S2C_ChatMessage out{};
            out.server_tick = (uint32_t)current_tick_;
            out.channel = in.channel;
            // fill ids
            if (auto itU = conn2user_.find(fromConn); itU != conn2user_.end()) out.from_user = itU->second;
            if (auto itC = conn2char_.find(fromConn); itC != conn2char_.end()) out.from_char = itC->second;
            if (auto itOwned = owned_.find(fromConn); itOwned != owned_.end() && !itOwned->second.empty())
                out.from_entity = eid_u32(itOwned->second.front());

            // Bound message length server-side (hard cap 256)
            const size_t kMaxText = 256;
            out.text = (in.text.size() > kMaxText) ? in.text.substr(0, kMaxText) : in.text;

            switch (in.channel) {
            case Shared::Channel::Local: {
                // Local radius
                const float R = 60.0f;
                RF::Transform me{};
                if (out.from_entity && state_.get_transform(eid_from_u32((uint32_t)out.from_entity), me)) {
                    // naive: broadcast to all conns whose player is within R (use your AOI for scale)
                    std::vector<RiftNetTransport::ConnId> conns;
                    net_.get_active_conns(conns);
                    for (auto c : conns) {
                        auto itOwn = owned_.find(c);
                        if (itOwn == owned_.end() || itOwn->second.empty()) continue;
                        RF::Transform pt{};
                        if (!state_.get_transform(itOwn->second.front(), pt)) continue;
                        const float dx = pt.px - me.px, dy = pt.py - me.py;
                        if ((dx * dx + dy * dy) <= (R * R)) send_chat_to(c, out);
                    }
                }
                break;
            }

            case Shared::Channel::Whisper: {
                // Resolve by exact targetName
                std::string target = in.targetName;
                if (target.empty()) break;
                // Try match against char_display_ first; else user_display_
                RiftNetTransport::ConnId tgtConn = 0;
                // scan online only (simple)
                for (auto& kv : conn2char_) {
                    const auto c = kv.first;
                    const auto cid = kv.second;
                    auto itName = char_display_.find(cid);
                    if (itName != char_display_.end() && _stricmp(itName->second.c_str(), target.c_str()) == 0) {
                        tgtConn = c; break;
                    }
                }
                if (!tgtConn) {
                    for (auto& kv : conn2user_) {
                        const auto c = kv.first;
                        const auto uid = kv.second;
                        auto itName = user_display_.find(uid);
                        if (itName != user_display_.end() && _stricmp(itName->second.c_str(), target.c_str()) == 0) {
                            tgtConn = c; break;
                        }
                    }
                }
                if (tgtConn) {
                    // echo to both sides (sender sees their whisper)
                    send_chat_to(tgtConn, out);
                    send_chat_to(fromConn, out);
                }
                break;
            }

            case Shared::Channel::Global: {
                // Very simple global
                std::vector<RiftNetTransport::ConnId> conns;
                net_.get_active_conns(conns);
                for (auto c : conns) send_chat_to(c, out);
                break;
            }

            case Shared::Channel::Party:
            case Shared::Channel::Guild:
            default:
                // Stubs; integrate with your party/guild later
                send_chat_to(fromConn, out); // at least send back to sender for now
                break;
            }
        }

        struct CharState {
            RiftBag::Bag bag;
            // …later: SQL rowversion, lastSaveTick, etc.
        };

        std::unordered_map<uint64_t/*charId*/, CharState> g_chars;
        std::unordered_map<RiftNetTransport::ConnId, uint64_t/*charId*/> conn2char;

        // trivial validator using your gating later (RiftComponents/RiftInventory)
        struct ServerValidator : RiftBag::IValidator {
            bool canPerformArmor(uint32_t def, RiftBag::Armor slot, int lvl, std::string* why) const override {
                (void)def; (void)slot; (void)lvl; if (why) why->clear(); return true; // TODO hook gates
            }
            bool canPerformWeapon(uint32_t def, uint8_t loadout, RiftBag::SetAB set, RiftBag::Hand hand,
                int lvl, std::string* why) const override {
                (void)def; (void)loadout; (void)set; (void)hand; (void)lvl; if (why) why->clear(); return true;
            }
        } kValidator;

#if RFS_USE_SHARDWORLD
        rshard::ShardWorld world_;
#endif
        // ---- Simple item + containers for Phase-2 ----
        struct SimpleItem { uint64_t iid{ 0 }; uint32_t defId{ 0 }; uint8_t kind{ 0 }; }; // kind optional
        struct SimpleBag { static constexpr size_t SLOTS = 32; std::array<std::optional<SimpleItem>, SLOTS> slots; };
        enum class ArmorSlot : uint8_t { Head, Chest, Legs, Hands, Feet, COUNT };
        struct SimpleEquip { std::array<std::optional<SimpleItem>, (size_t)ArmorSlot::COUNT> slots; };

        struct SimpleLoadoutSets {
            // Set A + Set B, main/off
            std::optional<SimpleItem> aMain, aOff, bMain, bOff;
        };

        // per-connection storage
        std::unordered_map<RiftNetTransport::ConnId, SimpleBag>        bags_;
        std::unordered_map<RiftNetTransport::ConnId, SimpleEquip>      equips_;
        std::unordered_map<RiftNetTransport::ConnId, SimpleLoadoutSets> loadouts_;
        std::atomic<uint64_t> iid_counter_{ 1 };
    
        std::unordered_map<uint32_t, std::pair<float, float>> npc_vel_staged_;
        // --- Persistence state ---
        std::unordered_map<uint64_t, std::array<uint8_t, 8>> rowver_;     // CharId -> rowversion
        std::unordered_map<uint64_t, bool>                  dirty_;       // CharId -> needs save
        uint64_t                                            last_auto_save_tick_ = 0;
        std::unordered_map<RiftNetTransport::ConnId, uint64_t> conn2user_;
        rshard::RiftShard shard_;

        inline void mark_dirty(uint64_t cid) { dirty_[cid] = true; }

        // Multi-tile physics
#if RFS_USE_SHARDWORLD
    // ShardWorld instance + compatibility aliases
        using TileSim = rshard::ShardWorld::TileSim;

        // Lightweight shim so legacy code that reads grid_.Cell/Halo still compiles
        struct GridShim { float Cell{ 512.f }; float Halo{ 24.f }; } grid_;
#else
    // Legacy multi-tile grid
        SimGrid grid_;
#endif
#if RFS_USE_SHARDWORLD
        btDynamicsWorld* world_for_eid(uint32_t eid) {
            return world_.worldForEid(eid);
        }


#endif

#if RFS_USE_SHARDWORLD
        // ShardWorld wrapper: return the tile by indices
        TileSim& ensure_tile(int ix, int iz) {
            return world_.ensureTile(ix, iz);
        }
#else
        TileSim& ensure_tile(int ix, int iz) {
            const int64_t k = ShardWorld::SimGrid::key(ix, iz);
            auto it = grid_.tiles.find(k);
            if (it != grid_.tiles.end()) return *it->second;

            auto ts = std::make_unique<TileSim>();
            ts->ix = ix; ts->iz = iz;
            ts->anchor = btVector3(ix * grid_.Cell, iz * grid_.Cell, 0.0f);

            // init per-tile world
            RFPhys::World::CreateDesc desc{};
            desc.gravity = { 0,0,-9.81f }; desc.enableMultithread = true; desc.solverPoolSize = 8;
            if (!ts->world.init(desc)) { std::cerr << "[phys] tile init failed (" << ix << "," << iz << ")\n"; }
            // optional: set solver/broadphase knobs same as before, but on ts->world.raw()

            auto* w = ts->world.raw();
            // attach terrain statics for this tile (+ optional halo); see Step 2 loader

            auto [insIt, ok] = grid_.tiles.emplace(k, std::move(ts));
            return *insIt->second;
        }
#endif
        TileSim& ensure_tile_at_world(float wx, float wy) {
            int ix = 0, iz = 0; ShardWorld::SimGrid::ixiz(wx, wy, grid_.Cell, ix, iz);
            return ensure_tile(ix, iz);
        }
#if RFS_USE_SHARDWORLD

#else
        TileSim* tile_of_eid(uint32_t eid) {
            auto it = grid_.where.find(eid);
            if (it == grid_.where.end()) return nullptr;
            auto jt = grid_.tiles.find(it->second);
            return jt == grid_.tiles.end() ? nullptr : jt->second.get();
        }
#endif
        btRigidBody* find_rb_in_tile(TileSim& T, uint32_t eid) {
            auto* w = T.world.raw(); if (!w) return nullptr;
            auto& arr = w->getCollisionObjectArray();
            for (int i = 0, n = arr.size(); i < n; ++i) {
                if (auto* rb = btRigidBody::upcast(arr[i])) {
                    if (rb->getUserIndex() == (int)eid) return rb;
                }
            }
            return nullptr;
        }

        // Build DB snapshot from our in-memory AscCharState
        static DB::AscSnapshot ToDbAsc(const AscCharState& s) {
            DB::AscSnapshot d{};
            d.cl = s.cl; d.cx = s.cx; d.rl = s.rl; d.rx = s.rx;
            for (auto& kv : s.nodes) if (kv.second.rank) d.nodes[kv.first] = kv.second.rank;
            return d;
        }

        // Apply DB snapshot into our in-memory AscCharState
        static void FromDbAsc(const DB::AscSnapshot& d, AscCharState& s) {
            s.cl = d.cl; s.cx = d.cx; s.rl = d.rl; s.rx = d.rx;
            s.nodes.clear();
            for (auto& kv : d.nodes) s.nodes[kv.first].rank = kv.second;
        }
        // ===== Auth helpers (private in RiftSyncServer) =====
        bool verify_password_argon2(const std::string& phc, const std::string& password) {
            return DB::verifyPHC(password, phc);
        }

        void send_login_result(RiftNetTransport::ConnId conn,
            uint8_t ok, S2C::LoginFailReason reason,
            const uint8_t sessionGuid16[16],
            uint64_t userId, uint64_t charId,
            const std::string& username,
            bool hasAlpha)
        {
            S2C::S2C_LoginResult out{};
            out.ok = ok;
            out.reason = reason;
            if (sessionGuid16) std::memcpy(out.sessionGuid, sessionGuid16, 16);
            out.userId = userId;
            out.charId = charId;
            out.username = username;
            out.hasAlpha = hasAlpha ? 1 : 0;

            std::vector<uint8_t> body; body.reserve(64);
            out.Pack(body);

            std::vector<uint8_t> frame;
            frame.reserve(8 + body.size());
            RWire::PackHeader(frame, RWire::Kind::S2C_LoginResult, (uint32_t)body.size(), RWire::kVersion);
            frame.insert(frame.end(), body.begin(), body.end());
            net_.send_to(conn, frame.data(), (uint32_t)frame.size());
        }
        // ---- Inventory delta → wire ----
        static void ServerSendDelta(RiftNetTransport& net,
            RiftNetTransport::ConnId conn,
            const RiftBag::Delta& d)
        {

            for (const auto& r : d.rows) {
                switch (r.where) {
                case RiftBag::Where::Grid:
                    if (r.slotIndex == -1) {
                        S2C::S2C_InventoryGridResized msg{};
                        msg.newCapacity = static_cast<uint8_t>(r.qty);
                        std::vector<uint8_t> b; RH::Pack(b, msg);
                        net.send_to(conn, b.data(), (uint32_t)b.size());
                    }
                    else {
                        S2C::InventoryRow row{};
                        row.where = S2C::InvWhere::Bag;
                        row.loadoutOrSlot = static_cast<uint8_t>(r.slotIndex);
                        row.iid = r.iid;
                        row.defId = r.def;

                        S2C::S2C_InventoryDelta one{};
                        one.rows.push_back(row);
                        std::vector<uint8_t> b; RH::Pack(b, one);
                        net.send_to(conn, b.data(), (uint32_t)b.size());
                    }
                    break;

                case RiftBag::Where::Armor: {
                    S2C::InventoryRow row{};
                    row.where = S2C::InvWhere::Armor;
                    row.loadoutOrSlot = static_cast<uint8_t>(r.slotIndex);
                    row.iid = r.iid;
                    row.defId = r.def;

                    S2C::S2C_InventoryDelta one{};
                    one.rows.push_back(row);
                    std::vector<uint8_t> b; RH::Pack(b, one);
                    net.send_to(conn, b.data(), (uint32_t)b.size());
                    break;
                }

                case RiftBag::Where::Weapon: {
                    const uint32_t key = static_cast<uint32_t>(r.slotIndex);
                    const uint8_t loadout = static_cast<uint8_t>(key >> 16);
                    const uint8_t setAB = static_cast<uint8_t>((key >> 8) & 0xFF);
                    const uint8_t hand = static_cast<uint8_t>(key & 0xFF);

                    S2C::InventoryRow row{};
                    row.where = S2C::InvWhere::Weapon;
                    row.loadoutOrSlot = loadout;
                    row.setAB = setAB;
                    row.hand = hand;
                    row.iid = r.iid;
                    row.defId = r.def;

                    S2C::S2C_InventoryDelta one{};
                    one.rows.push_back(row);
                    std::vector<uint8_t> b; RH::Pack(b, one);
                    net.send_to(conn, b.data(), (uint32_t)b.size());
                    break;
                }

                case RiftBag::Where::Active: {
                    const uint32_t key = static_cast<uint32_t>(r.slotIndex);
                    const uint8_t loadout = static_cast<uint8_t>(key >> 8);
                    const uint8_t setAB = static_cast<uint8_t>(key & 0xFF);

                    S2C::S2C_ActiveSetChanged ack{};
                    ack.activeLoadout = loadout;
                    ack.activeSetB = (setAB == 1);
                    std::vector<uint8_t> b; RH::Pack(b, ack);
                    net.send_to(conn, b.data(), (uint32_t)b.size());
                    break;
                }

                default: break;
                }
            }
        }

        void send_update_directive_and_close(RiftNetTransport::ConnId conn, const BuildInfo& b)
        {
            S2C::S2C_UpdateDirective ud{};
            ud.targetVersion = b.version;
            ud.zipUrl = b.zipUrl;
            // if your DB stores hex string, decode to 32 bytes; else copy binary
            // fill ud.sha256[...] here
            ud.bytes = (uint64_t)b.fileBytes;

            std::vector<uint8_t> body; ud.Pack(body);
            std::vector<uint8_t> frame;
            RWire::PackHeader(frame, RWire::Kind::S2C_UpdateDirective, (uint32_t)body.size(), RWire::kVersion);
            frame.insert(frame.end(), body.begin(), body.end());
            net_.send_to(conn, frame.data(), (uint32_t)frame.size());

            // close after directive to force patch
            // (let your transport do a graceful close if available)
            // optional: net_.close(conn);
        }

        void on_kill_award_xp(RF::EntityID killer, RF::EntityID target, bool ranged)
        {
            // Map killer -> owning conn -> charId
            uint64_t cid = 0;
            RiftNetTransport::ConnId ownerConn = 0;
            for (auto& kv : owned_) {
                for (auto id : kv.second) { if (eid_u32(id) == eid_u32(killer)) { ownerConn = kv.first; break; } }
                if (ownerConn) break;
            }
            if (!ownerConn) return;
            cid = conn2char_[ownerConn];

            // ---- XP side ----
            AscCharState& ds = ascension_.ofChar(cid);
            const uint32_t classGain = ranged ? 15u : 12u;
            const uint32_t resGain = ranged ? 8u : 10u;
            ds.cx += classGain;
            ds.rx += resGain;

            auto needCL = [](uint16_t L)->uint32_t { return 100u + 25u * L; };
            auto needRL = [](uint16_t L)->uint32_t { return  80u + 20u * L; };
            while (ds.cx >= needCL(ds.cl)) { ds.cx -= needCL(ds.cl); ++ds.cl; }
            while (ds.rx >= needRL(ds.rl)) { ds.rx -= needRL(ds.rl); ++ds.rl; }
            mark_dirty(cid);

            // HUD push
            if (auto itC = owned_.find(ownerConn); itC != owned_.end() && !itC->second.empty()) {
                send_progress_hud(ownerConn, itC->second.front());
            }
            const MonsterDef* md = nullptr;
            // TODO: when you attach md->id to spawned entity, replace the next two lines with a real lookup.
            int victimLevel = 1;
            if (RF::StatsComponent sc{}; state_.get_stats(target, sc)) { if (sc.level > 0) victimLevel = sc.level; }
            md = pick_monster_for_level(victimLevel);

            if (md) {
                uint64_t mdHash = std::hash<std::string>{}(md->id);
                uint64_t seed = mix3(cid, mdHash, current_tick_);
                std::mt19937_64 rng(seed);
                DropRoll dr = roll_drops_rng(*md, rng);
                award_drops_to_character(cid, dr);   // pushes into RiftBag + emits S2C_InventoryDelta
            }
            // ---- Quest ticks (unchanged simple demo) ----
            auto& qv = quests_[cid];
            for (auto& q : qv) {
                if (q.done) continue;
                if (q.id == 10001 || q.id == 10002) {
                    q.cur = std::min(q.need, q.cur + 1);
                    q.done = (q.cur == q.need);
                }
            }
        }


        // ---- Version/handshake gate per connection ----
        struct ConnGate { bool hello_ok = false; bool token_ok = false; uint16_t caps = 0; uint64_t userId = 0; uint32_t clientBuild = 0; uint32_t launcherBuild = 0; };
        std::unordered_map<RiftNetTransport::ConnId, ConnGate> gate_;

        // clock + state + snapshot + net
        RFT::RtClock clock_{};
        RF::RiftState state_{};
        std::vector<uint8_t> frame_{};
        RiftNetTransport net_{};

        // physics world
        RFPhys::World phys_{};
        // Terrain service + Bullet bodies for lifetime mgmt
        TerrainService terrain_{};
        std::vector<TerrainBulletObjects> terrain_bodies_{};
        btVector3 terrain_bias_{ 0,0,0 };
        // abilities
        std::unique_ptr<RiftAbilities::Module> abilities_{};
        std::unique_ptr<ServerAbilitiesBus>    abilities_bus_{};

        // ---- AI / API ----
        RiftAPI::API api_{};
        std::unique_ptr<RiftAI::Brain> ai_{};
        // ---- Lightweight NPC “component” & AI shim ----
        //enum class NpcType : uint8_t { None = 0, Grunt, Ranged, Boss, Wanderer };

        //struct NpcAI {
        //    NpcType type{ NpcType::None };
        //    std::string preset;
        //    float think_cooldown{ 0.0f };

        //    // Attack cadence
        //    float attack_cd{ 0.0f };
        //    uint32_t rng{ 0x9e3779b9u }; // per-NPC seed

        //    // Wanderer extras (if you use them)
        //    bool  hasGoal{ false };
        //    float home_x{ 0 }, home_y{ 0 };
        //    float wanderRadius{ 150.f };
        //    float goal_x{ 0 }, goal_y{ 0 };
        //    float idleTimer{ 0.0f };
        //};

        // Tiny RNG helpers
        //static inline float ai_rand01(uint32_t& s) {
        //    // xorshift32 → [0,1)
        //    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        //    return (s & 0x00ffffffu) / 16777216.0f;
        //}
        //static inline float next_attack_delay(uint32_t& s) {
        //    // uniform in [1.0, 2.0)
        //    return 1.0f + ai_rand01(s);
        //}


        // Sidecar registry: eid -> npc ai
        //std::unordered_map<uint32_t, NpcAI> npc_;

        static inline float face_yaw_from_dir(float dx, float dy) {
            // Our forward basis is (-sin(yaw), +cos(yaw)), so invert X for atan2
            return std::atan2(-dx, dy);
        }


        void send_progress_hud(RiftNetTransport::ConnId c, RF::EntityID player)
        {
            RF::Progression pr{};
            (void)state_.get_progression(player, pr); // defaults if missing

            uint64_t cid = 0;
            for (auto& kv : owned_) if (!kv.second.empty() && kv.second.front().v == player.v)
            {
                for (auto& m : conn2char_) if (m.first == kv.first) cid = m.second;
            }
            if (cid) {
                auto it = ascension_.chars.find(cid);
                if (it != ascension_.chars.end()) {
                    const AscCharState& ds = it->second;
                    pr.resonanceLevel = ds.rl;
                    pr.resonanceXP = ds.rx;
                    pr.classLevel = ds.cl;
                    pr.classXP = ds.cx;
                }
            }

            const uint16_t cl = pr.classLevel;
            const uint32_t cx = pr.classXP;
            const uint32_t cxMx = std::max(1u, RF::Progression::ClassNeed((uint16_t)(pr.classLevel + 1)));
            const uint16_t rl = pr.resonanceLevel;
            const uint32_t rx = pr.resonanceXP;
            const uint32_t rxMx = std::max(1u, RF::Progression::ResonanceNeed((uint16_t)(pr.resonanceLevel + 1)));

            std::vector<uint8_t> frame;
            frame.reserve(8 + 20);

            RWire::Header hh{ (uint16_t)RWire::Kind::S2C_ProgressHUD, RWire::kVersion, 20u };
            RWire::PackHeader(frame, hh);

            auto put_u16 = [&](uint16_t v) {
                frame.push_back(uint8_t(v & 0xFF));
                frame.push_back(uint8_t((v >> 8) & 0xFF));
                };
            auto put_u32 = [&](uint32_t v) {
                frame.push_back(uint8_t((v >> 0) & 0xFF));
                frame.push_back(uint8_t((v >> 8) & 0xFF));
                frame.push_back(uint8_t((v >> 16) & 0xFF));
                frame.push_back(uint8_t((v >> 24) & 0xFF));
                };

            put_u16(cl);
            put_u32(cx);
            put_u32(cxMx);
            put_u16(rl);
            put_u32(rx);
            put_u32(rxMx);

            net_.send_to(c, frame.data(), (uint32_t)frame.size());
        }



        // In RiftSyncServer (private:)
        struct IgnoreTwoRay : public btCollisionWorld::ClosestRayResultCallback {
            int ignoreA, ignoreB;
            IgnoreTwoRay(const btVector3& from, const btVector3& to, int a, int b)
                : btCollisionWorld::ClosestRayResultCallback(from, to), ignoreA(a), ignoreB(b) {}

            btScalar addSingleResult(btCollisionWorld::LocalRayResult& rayResult,
                bool normalInWorldSpace) override {
                const btCollisionObject* co = rayResult.m_collisionObject;
                const int u = co ? co->getUserIndex() : 0;
                if (u == ignoreA || u == ignoreB) return btScalar(1.0);   // skip
                return ClosestRayResultCallback::addSingleResult(rayResult, normalInWorldSpace);
            }
        };



        // bool has_line_of_sight(const RF::Transform& a, const RF::Transform& b, uint32_t ignoreEid)
        bool has_line_of_sight(const RF::Transform& a,
            const RF::Transform& b,
            uint32_t shooterEid,
            uint32_t targetEid)
        {
            // Use shooter's tile
            TileSim* T = tile_of_eid(shooterEid);
            if (!T) return true;
            btDynamicsWorld* w = T->world.raw();
            if (!w) return true;

            const btVector3 fromL(a.px - T->anchor.x(), a.py - T->anchor.y(), a.pz + 0.6f);
            const btVector3 toL(b.px - T->anchor.x(), b.py - T->anchor.y(), b.pz + 0.6f);

            // Avoid absurd rays (DBVT edge cases)
            const btVector3 d = toL - fromL;
            const btScalar  d2 = d.length2();
            if (d2 < btScalar(1e-8)) return true;

            btCollisionWorld::AllHitsRayResultCallback cb(fromL, toL);
            cb.m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
            cb.m_collisionFilterMask = btBroadphaseProxy::AllFilter;
            w->rayTest(fromL, toL, cb);
            if (!cb.hasHit()) return true;

            for (int i = 0; i < cb.m_collisionObjects.size(); ++i) {
                const btCollisionObject* co = cb.m_collisionObjects[i];
                const int u = co ? co->getUserIndex() : 0;
                if (u == (int)shooterEid || u == (int)targetEid) continue;
                return false;
            }
            return true;
        }


        void register_npc(RF::EntityID id, const std::string& aiPresetStr) {
            std::string p = aiPresetStr; for (auto& c : p) c = (char)std::tolower((unsigned char)c);

            if (p.find("ranged") != std::string::npos) {
                api_.tagAdd("ai_minion", id);
                api_.tagAdd("ai_ranged", id);         // <-- needed for the ranged guard
            }
            else if (p.find("grunt") != std::string::npos) {
                api_.tagAdd("ai_minion", id);
            }
            else if (p.find("boss") != std::string::npos) {
                api_.tagAdd("ai_boss", id);
            }
            else if (p.find("wander") != std::string::npos) {
                api_.tagAdd("ai_wanderer", id);
            }
        }

        RiftNetTransport::ConnId current_conn_{ 0 };
        uint64_t last_snapshot_tick_{ 0 };

        std::vector<RF::EntityID> ids_{};
        std::unordered_map<uint32_t, InputState> input_{};
        std::unordered_map<RiftNetTransport::ConnId, std::vector<RF::EntityID>> owned_{};

        struct Counters {
            uint64_t window_start_tick = 0;
            uint64_t snapshot_bytes = 0;
            uint64_t snapshot_entities = 0;
            size_t   frames_sent_start = 0;
        } cnt_{};

    #if RFS_HAS_SELF_CHECK
        RiftSelfCheck selfcheck_{};
    #endif

        Perf::Budgets budgets_{};
    };

    // ===== Console helpers: out-of-class definitions =====
    bool RiftSyncServer::Impl::ConsoleAscDump() {
        if (owned_.empty()) return false;
        auto conn = owned_.begin()->first;

        uint64_t cid = 0;
        if (auto it = conn2char_.find(conn); it != conn2char_.end()) cid = it->second;
        if (!cid) return false;

        const AscCharState& ds = ascension_.ofChar(cid);
        std::cout << "[asc] RL=" << ds.rl
            << " CL=" << ds.cl
            << " nodes=" << ds.nodes.size() << "\n";
        for (const auto& kv : ds.nodes) {
            if (kv.second.rank) {
                std::cout << "  #" << kv.first << " rank=" << kv.second.rank << "\n";
            }
        }
        return true;
    }

    bool RiftSyncServer::Impl::ConsoleAscRank(uint32_t nodeId) {
        if (nodeId == 0 || owned_.empty()) return false;
        auto conn = owned_.begin()->first;

        uint64_t cid = 0;
        if (auto it = conn2char_.find(conn); it != conn2char_.end()) cid = it->second;
        if (!cid) return false;

        AscCharState& ds = ascension_.ofChar(cid);
        uint16_t& r = ds.nodes[nodeId].rank;   // create or fetch
        if (r < 10) ++r;                       // simple cap for now

        std::cout << "[asc] OK node=" << nodeId << " -> rank=" << r << "\n";
        mark_dirty(cid);

        auto itOwned = owned_.find(conn);
        if (itOwned != owned_.end() && !itOwned->second.empty()) {
            send_progress_hud(conn, itOwned->second.front());
        }
        return true;
    }

    // ---------- RiftSyncServer public facade (pImpl) ----------
    RiftSyncServer::RiftSyncServer()
        : impl_(new RiftSyncServer::Impl()) {
    }

    RiftSyncServer::~RiftSyncServer() {
        delete impl_;
        impl_ = nullptr;
    }

    bool RiftSyncServer::init(uint32_t dt_us, uint64_t start_tick) {
        return impl_->init(dt_us, start_tick);
    }

    bool RiftSyncServer::start_network(uint16_t port) {
        return impl_->start_network(port);
    }

    void RiftSyncServer::tick_once() {
        impl_->tick_once();
    }

    void RiftSyncServer::shutdown() {
        impl_->shutdown();
    }

    void RiftSyncServer::enqueue_command(const riftcmd::Command& c) {
        impl_->enqueue_command(c);
    }

    void RiftSyncServer::spawn_entities_clustered(uint32_t n,
        float ringRadiusM,
        int   clusters,
        float clusterRadius,
        bool  make_ai) {
        impl_->spawn_entities_clustered(n, ringRadiusM, clusters, clusterRadius, make_ai);
    }

    bool RiftSyncServer::ConsoleAscDump() {
        return impl_->ConsoleAscDump();
    }

    bool RiftSyncServer::ConsoleAscRank(uint32_t nodeId) {
        return impl_->ConsoleAscRank(nodeId);
    }

    //// ===================== main() =====================
    //int main() {
    //    RiftNet::Logging::Logger::Init();
    //    TimerResolutionScope _hires(1);
    //    std::cout << "--- RiftSyncServer (TerrainService RAW32 tiling) ---\n";

    //    try {
  

    //        RiftSyncServer server;

    //        if (!server.init(RFK::DT_US, 0)) { std::cerr << "ERROR: init failed\n"; return 1; }

    //        if (!server.start_network(RFK::LISTEN_PORT)) { std::cerr << "ERROR: network init failed\n"; return 2; }
    //        server.spawn_entities_clustered(RFK::ENTS, /*ringRadiusM=*/150.f,
    //            /*clusters=*/8, /*clusterRadius=*/7.5f,
    //            /*make_ai=*/true);
    //        const double hertz = 1'000'000.0 / RFK::DT_US;
    //        std::cout << "Starting loop at " << hertz << " Hz.\n";
    //        std::cout << "Type commands (e.g. \"spawn --arch=1 x=0 y=0 count=5\"), or \"quit\" to stop.\n";

    //        std::stop_source stop_src;

    //        // game loop
    //        std::jthread loop([&](std::stop_token st) {
    //            const auto tick_dur = std::chrono::microseconds(RFK::DT_US);
    //            while (!st.stop_requested()) {
    //                auto t0 = std::chrono::steady_clock::now();
    //                server.tick_once();
    //                auto t1 = std::chrono::steady_clock::now();
    //                auto el = t1 - t0; if (el < tick_dur) std::this_thread::sleep_for(tick_dur - el);
    //            }

    //            });

    //        // stdin admin console
    //        std::jthread console([&](std::stop_token st) {
    //            std::string line;
    //            while (!st.stop_requested() && std::getline(std::cin, line)) {
    //                if (line == "quit" || line == "exit") { stop_src.request_stop(); break; }
    //                riftcmd::Command cmd{};
    //                if (line.rfind("asc ", 0) == 0) {
    //                    // asc dump | asc rank 1000a
    //                    std::istringstream ss(line);
    //                    std::string asc, sub; ss >> asc >> sub;
    //                    if (sub == "dump") {
    //                        (void)server.ConsoleAscDump();
    //                        continue;
    //                    }
    //                    else if (sub == "rank") {
    //                        uint32_t node = 0; ss >> node;
    //                        (void)server.ConsoleAscRank(node);
    //                        continue;
    //                    }
    //                }
    //                if (riftcmd::parseTextLine(line, cmd)) {
    //                    server.enqueue_command(cmd);
    //                }
    //                else if (!line.empty()) {
    //                    std::cout << "[cmd] parse failed: " << line << "\n";
    //                }
    //            }
    //            });

    //        console.join();
    //        stop_src.request_stop();
    //        loop.join();
    //        std::cout << "Server shut down cleanly.\n";
    //        return 0;

    //    }
    //    catch (const std::exception& e) { std::cerr << "Fatal exception: " << e.what() << "\n"; }
    //    catch (...) { std::cerr << "Fatal exception: unknown\n"; }
    //    return 99;
    //}