// RiftPhys_Game_Tests.cpp

#include "pch.h"

#include <iostream>
#include <unordered_map>
#include <vector>
#include <cmath>
#include <mutex>
#include <string>

#include "include/riftphys-rust/riftphys-rust_api.hpp"

#include "include/RiftShared/Math.hpp"             // RF::Vec3
#include "include/RiftShared/Ids.hpp"              // RF::EntityID (if needed)

#include "include/RiftAbilities/RiftAbilities.hpp"
#include "include/RiftAbilities/Hooks.hpp"
#include "include/RiftAbilities/AbilityData.hpp"
#include "include/RiftAbilities/AbilityRuntime.hpp"

// JSON helpers – from RiftInventory_Bench
#include "include/RiftAbilities/AbilityLoader.hpp"   // LoadStatuses, LoadAbilitiesPackFromFile, MakeResolverFrom

#include "nlohmann/json.hpp"

namespace RPR = RiftPhysRust;
namespace RD = RiftAbilities;
namespace RA = RiftAbilitiesRuntime;

using Hooks = RiftAbilities::Hooks;
using EntityID = RiftAbilities::EntityID; // Ability system's entity id type
using Vec3 = RF::Vec3;

// ------------------------------------------------------------
// Simple Vec3 helpers
// ------------------------------------------------------------
static inline Vec3 v3(float x, float y, float z) { return Vec3{ x, y, z }; }

static inline Vec3 v3_add(const Vec3& a, const Vec3& b) {
    return v3(a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline Vec3 v3_sub(const Vec3& a, const Vec3& b) {
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline float v3_dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline float v3_len(const Vec3& a) {
    return std::sqrt(v3_dot(a, a));
}

static inline Vec3 v3_norm(const Vec3& a) {
    float L = v3_len(a);
    if (L <= 1e-6f) return v3(0, 0, 0);
    float inv = 1.0f / L;
    return v3(a.x * inv, a.y * inv, a.z * inv);
}

// ------------------------------------------------------------
// Minimal combat representation (no RiftCombat, no RiftState)
// ------------------------------------------------------------
struct CombatStats {
    double hpCur{ 0.0 };
    double hpMax{ 0.0 };
    double willCur{ 0.0 };
    double willMax{ 0.0 };
};

struct EntityBinding {
    uint32_t    bodyId{ 0 };  // RiftPhys body id
    CombatStats stats{};
};

struct GameCtx {
    RPR::World* world = nullptr;
    std::unordered_map<EntityID, EntityBinding> entities;
};

// Utility: map RiftPhys vec ↔ Vec3
static inline Vec3 ToAbilityVec(const RPhysVec3& p) {
    return v3(p.x, p.y, p.z);
}

static inline RPhysVec3 ToPhysVec(const Vec3& v) {
    return RPR::MakeVec3(v.x, v.y, v.z);
}

// Just use small integer ids in this harness
static constexpr RF::EntityID ENT_PLAYER{ 1 };
static constexpr RF::EntityID ENT_VAELITH{ 2 };


// ------------------------------------------------------------
// Physics setup
// ------------------------------------------------------------
static void SetupPhysicsWorld(GameCtx& ctx)
{
    ctx.world = new RPR::World(256, 512);
    if (!ctx.world->IsValid()) {
        std::cout << "[F] riftphys world create FAILED\n";
        std::abort();
    }
    ctx.world->SetEpoch(1ull);
    ctx.world->SetRngSeed(0xDEADBEEFCAFEBABEull);

    // Ground plane
    RPhysBoxBodyDesc ground{};
    ground.pose.pos = RPR::MakeVec3(0.0f, -0.5f, 0.0f);
    ground.pose.rot = RPR::MakeQuat(0, 0, 0, 1);
    ground.hx = 50.0f;
    ground.hy = 0.5f;
    ground.hz = 50.0f;
    ground.mass = 0.0f;
    ground.body_type = RPHYS_BODY_STATIC;
    ground.material.mu_static = 0.9f;
    ground.material.mu_dynamic = 0.8f;
    ground.material.restitution = 0.0f;
    ground.user_tag = 0;
    ctx.world->AddBox(ground);

    // Player capsule
    RPhysCapsuleBodyDesc p{};
    p.pose.pos = RPR::MakeVec3(0.0f, 1.0f, -4.0f);
    p.pose.rot = RPR::MakeQuat(0, 0, 0, 1);
    p.vel.lin = RPR::MakeVec3(0, 0, 0);
    p.vel.ang = RPR::MakeVec3(0, 0, 0);
    p.radius = 0.45f;
    p.half_height = 0.9f;
    p.mass = 80.0f;
    p.body_type = RPHYS_BODY_DYNAMIC;
    p.material.mu_static = 0.8f;
    p.material.mu_dynamic = 0.7f;
    p.material.restitution = 0.0f;
    p.user_tag = 1;
    uint32_t pBody = ctx.world->AddCapsule(p);

    // Vaelith – big capsule
    RPhysCapsuleBodyDesc v{};
    v.pose.pos = RPR::MakeVec3(0.0f, 2.5f, 4.0f);
    v.pose.rot = RPR::MakeQuat(0, 0, 0, 1);
    v.vel.lin = RPR::MakeVec3(0, 0, 0);
    v.vel.ang = RPR::MakeVec3(0, 0, 0);
    v.radius = 1.2f;
    v.half_height = 3.0f;
    v.mass = 999.0f;
    v.body_type = RPHYS_BODY_DYNAMIC;
    v.material.mu_static = 0.9f;
    v.material.mu_dynamic = 0.8f;
    v.material.restitution = 0.0f;
    v.user_tag = 2;
    uint32_t vBody = ctx.world->AddCapsule(v);

    std::cout << "[F] RiftPhys world ready: playerBody=" << pBody
        << " vaelithBody=" << vBody << "\n";

    // Bindings – stats filled later
    ctx.entities[ENT_PLAYER].bodyId = pBody;
    ctx.entities[ENT_VAELITH].bodyId = vBody;
}

// ------------------------------------------------------------
// Simple combat setup
// ------------------------------------------------------------
static void SetupCombat(GameCtx& ctx)
{
    {
        auto& p = ctx.entities[ENT_PLAYER].stats;
        p.hpCur = 250.0;
        p.hpMax = 250.0;
        p.willCur = 40.0;
        p.willMax = 40.0;
    }
    {
        auto& v = ctx.entities[ENT_VAELITH].stats;
        v.hpCur = 100000.0;
        v.hpMax = 100000.0;
        v.willCur = 1000.0;
        v.willMax = 1000.0;
    }
}

// ------------------------------------------------------------
// Status tracking for this bench
// ------------------------------------------------------------
struct StatusState {
    std::mutex m;
    std::unordered_map<EntityID,
        std::unordered_map<RiftAbilities::StatusId, int>> active;
};

// ------------------------------------------------------------
// Hooks builder (no RiftCombat, no RiftState)
// ------------------------------------------------------------
Hooks BuildHooks(GameCtx& ctx, StatusState& sm)
{
    Hooks h{};

    GameCtx* ctxPtr = &ctx;

    auto findBinding = [ctxPtr](EntityID id) -> EntityBinding* {
        auto it = ctxPtr->entities.find(id);
        return (it == ctxPtr->entities.end()) ? nullptr : &it->second;
        };

    // Minimal position helpers: read from physics world
    auto get_pos = [ctxPtr, findBinding](EntityID id) -> Vec3 {
        auto* b = findBinding(id);
        if (!b) return v3(0, 0, 0);

        RPhysIsometry pose{};
        if (!ctxPtr->world->GetPose(b->bodyId, pose))
            return v3(0, 0, 0);

        return ToAbilityVec(pose.pos);
        };

    auto get_forward = [](EntityID) -> Vec3 {
        // For now just +Z; you can derive from quat later
        return v3(0, 0, 1);
        };

    // ========== Ability hooks ==========

    h.get_weapon_class = [](EntityID) {
        return RiftAbilities::WeaponClass::Melee;
        };

    h.get_class_base = [](EntityID /*ent*/, const char* cls) -> float {
        // Simple: Solar base 50, others 100
        return (std::strcmp(cls, "Solar") == 0) ? 50.0f : 100.0f;
        };

    h.get_actor_pos = get_pos;
    h.get_actor_forward = get_forward;

    h.spend_will = [findBinding](EntityID ent, float cost) -> bool {
        auto* b = findBinding(ent);
        if (!b) return false;

        if (b->stats.willCur < static_cast<double>(cost)) return false;

        b->stats.willCur -= static_cast<double>(cost);
        if (b->stats.willCur < 0.0)
            b->stats.willCur = 0.0;

        return true;
        };

    h.on_cooldown = [](EntityID, RiftAbilities::AbilityId) { return false; };
    h.start_cooldown = [](EntityID, RiftAbilities::AbilityId, float) {};

    h.roll_crit = [](EntityID,
        RiftAbilities::AbilityId,
        uint64_t tick,
        float bonus)
        {
            return ((tick % 10ull) == 0ull) || (bonus >= 0.10f);
        };

    h.crit_multiplier = []() { return 1.5f; };

    // query_cone via positions + physics-space forward
    h.query_cone = [ctxPtr, get_pos, get_forward](EntityID caster,
        float rangeM,
        float arcDeg)
        -> std::vector<EntityID>
        {
            std::vector<EntityID> out;
            Vec3 origin = get_pos(caster);
            Vec3 forward = v3_norm(get_forward(caster));
            float cosHalf = std::cos(0.5f * arcDeg * 3.14159265f / 180.0f);

            for (auto& kv : ctxPtr->entities) {
                EntityID eid = kv.first;
                if (eid == caster) continue;

                Vec3 pos = get_pos(eid);
                Vec3 toT = v3_sub(pos, origin);
                float dist = v3_len(toT);
                if (dist <= 1e-3f || dist > rangeM) continue;

                Vec3 dir = v3_norm(toT);
                float c = v3_dot(dir, forward);
                if (c >= cosHalf)
                    out.push_back(eid);
            }
            return out;
        };

    // query_radial via positions
    h.query_radial = [ctxPtr, get_pos](EntityID caster,
        Vec3 center,
        float radius)
        -> std::vector<RiftAbilities::RadialHit>
        {
            std::vector<RiftAbilities::RadialHit> out;
            (void)caster;

            for (auto& kv : ctxPtr->entities) {
                EntityID eid = kv.first;
                Vec3 pos = get_pos(eid);
                Vec3 d = v3_sub(pos, center);
                float dist = v3_len(d);
                if (dist <= radius) {
                    RiftAbilities::RadialHit rh{ eid, dist, pos };
                    out.push_back(rh);
                }
            }
            return out;
        };

    // raycast – uses RiftPhys directly
    h.raycast = [ctxPtr, findBinding](EntityID caster,
        Vec3 origin,
        Vec3 dir,
        uint32_t /*mask*/)
        -> RiftAbilities::ProjectileImpact
        {
            auto* b = findBinding(caster);
            uint32_t ignoreBody = b ? b->bodyId : 0;

            RPhysRayQuery q{};
            q.origin = ToPhysVec(origin);
            q.dir = ToPhysVec(v3_norm(dir));
            q.max_distance = 60.0f;
            q.ignore_body = ignoreBody;

            RPhysRayHit hit{};
            ctxPtr->world->Raycast(q, hit);

            if (hit.hit) {
                EntityID target = 0;
                for (auto& kv : ctxPtr->entities) {
                    auto  eid = kv.first;
                    auto& bind = kv.second;
                    if (bind.bodyId == hit.body_id) {
                        target = eid;
                        break;
                    }
                }
                return RiftAbilities::ProjectileImpact{
                    true,
                    target,
                    ToAbilityVec(hit.point)
                };
            }

            return RiftAbilities::ProjectileImpact{
                false,
                static_cast<EntityID>(0),
                v3(0, 0, 0)
            };
        };

    // Damage → local CombatStats
    h.apply_damage = [ctxPtr, findBinding](EntityID src,
        EntityID dst,
        const RiftAbilities::DamageSpec& ds)
        {
            (void)src;
            auto* bDst = findBinding(dst);
            if (!bDst) return;

            bDst->stats.hpCur -= ds.amount;
            if (bDst->stats.hpCur < 0.0)
                bDst->stats.hpCur = 0.0;
        };

    // simple status map
    h.apply_status = [&sm](EntityID ent,
        RiftAbilities::StatusId sid,
        float /*dur*/,
        float /*data*/)
        {
            std::lock_guard<std::mutex> lk(sm.m);
            sm.active[ent][sid] += 1;
        };

    h.has_status = [&sm](EntityID ent,
        RiftAbilities::StatusId sid) -> bool
        {
            std::lock_guard<std::mutex> lk(sm.m);
            auto it = sm.active.find(ent);
            if (it == sm.active.end()) return false;
            return it->second.count(sid) != 0;
        };

    h.remove_status = [&sm](EntityID ent,
        RiftAbilities::StatusId sid)
        {
            std::lock_guard<std::mutex> lk(sm.m);
            auto it = sm.active.find(ent);
            if (it == sm.active.end()) return;
            it->second.erase(sid);
        };

    h.push_fx = [](EntityID, const RiftAbilities::AbilityFX&) {};
    h.say = [](EntityID, const char*) {};

    // boss/env hooks left null for now

    return h;
}

// ------------------------------------------------------------
// Ability pack loading
// ------------------------------------------------------------
static std::shared_ptr<RD::Pack> LoadAllAbilityPacks(RD::StatusResolver& outSR)
{
    std::unordered_map<std::string, uint32_t>           statusId;
    std::unordered_map<std::string, RD::StatusApplyData> statusDef;

    bool stsOK = LoadStatuses(".\\data\\abilities\\rift_statuses_v1.json",
        statusId, statusDef);

    RD::Pack pack;
    pack.schema = "rift_abilities_all.v1";
    pack.audience = RD::Audience::Player;

    bool okU = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_universal_abilities_v1.json", pack);
    bool okP = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_player_abilities_v1.json", pack);
    bool okM = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_monster_abilities_v1.json", pack);
    bool okVB = LoadAbilitiesPackFromFile(".\\data\\abilities\\rift_vaelith_abilities_v1.json", pack);

    if (!stsOK || !(okU || okP || okM || okVB)) {
        std::cout << "[E] abilities JSON missing – use your SeedAbilitiesPackFallback here if you want.\n";
        outSR = RD::StatusResolver{};
        return std::make_shared<RD::Pack>(pack);
    }

    outSR = MakeResolverFrom(statusId, statusDef);
    std::cout << "[I] Abilities JSON loaded: abilities=" << pack.byId.size()
        << " statuses=" << statusId.size() << "\n";

    return std::make_shared<RD::Pack>(std::move(pack));
}

static uint32_t HashId(const std::string& s) {
    return static_cast<uint32_t>(std::hash<std::string>{}(s));
}

// ------------------------------------------------------------
// Scenario: player basic + Sunlance vs Vaelith
// ------------------------------------------------------------
static void Scenario_AbilitiesVsVaelith(GameCtx& ctx,
    const std::shared_ptr<RD::Pack>& pack,
    const Hooks& hooks,
    RD::StatusResolver& SR)
{
    using namespace std::chrono;

    const double dtS = 1.0 / 60.0;
    auto runTick = [&]() {
        ctx.world->Step(static_cast<float>(dtS));
        };

    // Exec context
    RA::ExecCtx ectx{ ENT_PLAYER, 0, "All", 0 };

    const uint32_t A_BASIC = HashId("player/universal/Basic_Attack");
    const uint32_t A_SUN = HashId("player/solar/L1_Sunlance");

    auto& vStats = ctx.entities[ENT_VAELITH].stats;
    auto& pStats = ctx.entities[ENT_PLAYER].stats;

    std::cout << "\n[F] Scenario: Basic_Attack + Sunlance into Vaelith (physics-backed)\n";
    std::cout << "  Before: Vaelith HP=" << vStats.hpCur
        << " Will=" << vStats.willCur << "\n";

    // 1) Basic Attack
    ectx.abilityId = A_BASIC;
    ectx.tick = 1;
    RA::Execute(*pack, ectx, hooks, SR);
    for (int i = 0; i < 5; ++i) runTick();

    std::cout << "  After Basic_Attack: Vaelith HP=" << vStats.hpCur
        << " Player Will=" << pStats.willCur << "\n";

    // 2) Sunlance (RayBox / raycast)
    ectx.abilityId = A_SUN;
    ectx.tick = 2;
    RA::Execute(*pack, ectx, hooks, SR);
    for (int i = 0; i < 5; ++i) runTick();

    std::cout << "  After Sunlance:    Vaelith HP=" << vStats.hpCur
        << " Player Will=" << pStats.willCur << "\n";
}

// ------------------------------------------------------------
// main
// ------------------------------------------------------------
int main()
{
    std::cout << "RiftPhys_Game_Tests — Rust core harness (no RiftCombat)\n";

    GameCtx ctx{};
    SetupPhysicsWorld(ctx);
    SetupCombat(ctx);

    StatusState       statusState;
    RD::StatusResolver SR{};
    auto pack = LoadAllAbilityPacks(SR);

    Hooks hooks = BuildHooks(ctx, statusState);

    Scenario_AbilitiesVsVaelith(ctx, pack, hooks, SR);

    std::cout << "\n[done]\n";

    delete ctx.world;
    ctx.world = nullptr;

    return 0;
}
