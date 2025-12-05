#include <iostream>
#include <vector>
#include <string>
#include <unordered_map>
#include <cmath>
#include <chrono>
#include <cassert>
#include <iomanip>

// Include the Runtime and the Native Logic we want to test
#include "include/RiftAbilities/AbilityRuntime.hpp"
#include "src/core/player/riftstep/riftstep.hpp" 
#include "include/RiftShared/Math.hpp"

// -----------------------------------------------------------------------------
// MOCK ENGINE STATE
// -----------------------------------------------------------------------------
// We simulate a game world without needing the heavy ECS or PhysX.
struct MockEntity {
    uint32_t id;
    RF::Vec3 pos;
    float hp;
    float radius;
    std::string name;
};

struct MockWorld {
    std::unordered_map<uint32_t, MockEntity> entities;
    uint32_t next_id = 1;

    uint32_t spawn(RF::Vec3 p, std::string n, float hp = 100.f) {
        uint32_t id = next_id++;
        entities[id] = { id, p, hp, 0.5f, n };
        return id;
    }

    MockEntity* get(uint32_t id) {
        if (entities.find(id) != entities.end()) return &entities[id];
        return nullptr;
    }
};

MockWorld WORLD;

// -----------------------------------------------------------------------------
// HELPER MATH
// -----------------------------------------------------------------------------
float dist_sq(const RF::Vec3& a, const RF::Vec3& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

// -----------------------------------------------------------------------------
// HOOK IMPLEMENTATION
// This bridges the AbilityRuntime to our MockWorld.
// -----------------------------------------------------------------------------
RiftAbilities::Hooks CreateMockHooks() {
    RiftAbilities::Hooks H;

    // 1. Get Position
    H.get_actor_pos = [](RF::EntityID eid) {
        if (auto* e = WORLD.get(eid.v)) return e->pos;
        return RF::Vec3{ 0,0,0 };
        };

    // 2. Get Forward Vector (Assumes looking down +Y for simplicity)
    H.get_actor_forward = [](RF::EntityID eid) {
        return RF::Vec3{ 0, 1, 0 };
        };

    // 3. Apply Damage
    H.apply_damage = [](RF::EntityID src, RF::EntityID tgt, RiftAbilities::DamageSpec spec) {
        if (auto* e = WORLD.get(tgt.v)) {
            e->hp -= spec.amount;
            std::cout << "   [DMG] " << e->name << " (ID " << tgt.v << ") took "
                << spec.amount << " damage (" << spec.tag << "). Remaining HP: " << e->hp << "\n";
        }
        };

    // 4. Query Radial (Find entities in radius)
    H.query_radial = [](RF::EntityID src, RF::Vec3 origin, float r) {
        std::vector<RiftAbilities::RadialHit> hits;
        float r2 = r * r;
        for (auto& kv : WORLD.entities) {
            float d2 = dist_sq(kv.second.pos, origin);
            if (d2 <= r2) {
                // Simple hit check
                hits.push_back({ RF::EntityID{kv.first}, std::sqrt(d2), kv.second.pos });
            }
        }
        return hits;
        };

    // 5. Raycast (Simple Sphere Intersection)
    H.raycast = [](RF::EntityID src, RF::Vec3 start, RF::Vec3 end, uint32_t ignore) {
        RiftAbilities::RayHit hit{};
        hit.hit = false;

        RF::Vec3 dir = { end.x - start.x, end.y - start.y, end.z - start.z };
        float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (len < 0.001f) return hit;

        RF::Vec3 dirN = { dir.x / len, dir.y / len, dir.z / len };

        float closest = 9999.f;

        // Naive ray vs sphere check against all entities
        for (auto& kv : WORLD.entities) {
            if (kv.first == src.v) continue; // Don't hit self

            // Vector from ray start to sphere center
            RF::Vec3 L = { kv.second.pos.x - start.x, kv.second.pos.y - start.y, kv.second.pos.z - start.z };
            float tca = L.x * dirN.x + L.y * dirN.y + L.z * dirN.z;

            if (tca < 0) continue; // Behind ray

            float d2 = (L.x * L.x + L.y * L.y + L.z * L.z) - (tca * tca);
            float rad2 = kv.second.radius * kv.second.radius;

            if (d2 > rad2) continue; // Miss

            float thc = std::sqrt(rad2 - d2);
            float t0 = tca - thc;
            float t1 = tca + thc;

            if (t0 < closest && t0 <= len) {
                closest = t0;
                hit.hit = true;
                hit.hitEid.v = kv.first;
                hit.hitPoint = { start.x + dirN.x * t0, start.y + dirN.y * t0, start.z + dirN.z * t0 };
            }
        }
        return hit;
        };

    return H;
}

// -----------------------------------------------------------------------------
// TESTS
// -----------------------------------------------------------------------------

void Test_SolarBurst_DataDriven() {
    std::cout << "\n>>> TEST: Solar Burst (Data Driven) <<<\n";

    // 1. Setup World
    WORLD.entities.clear();
    uint32_t player = WORLD.spawn({ 0,0,0 }, "Player");
    uint32_t enemy1 = WORLD.spawn({ 2,0,0 }, "CloseEnemy"); // Inside 3m
    uint32_t enemy2 = WORLD.spawn({ 4,0,0 }, "FarEnemy");   // Outside 3m

    // 2. Construct Ability Data (Simulating JSON load)
    RiftAbilities::AbilityDef solar{};
    solar.id_hash = 100;
    solar.name = "Solar Burst";
    solar.tuning.scalarVsBase = 50.0f; // Base damage
    solar.tuning.bundle.radiant = 1.0f; // 100% radiant

    // Define Variant "All" (Default)
    RiftAbilities::VariantDef var{};
    var.kind = RiftAbilities::DeliveryKind::PBAoE;
    var.radius_m = 3.0f;
    var.min_pct = 0.5f; // 50% damage at edge
    solar.variants["All"] = var;

    RiftAbilities::AbilityPack pack;
    pack.by_id[100] = solar;

    // 3. Execution Context
    RiftAbilitiesRuntime::ExecCtx ctx{};
    ctx.caster.v = player;
    ctx.abilityId = 100;
    ctx.weaponClass = "All";

    // 4. Run
    auto hooks = CreateMockHooks();
    RiftAbilitiesRuntime::StatusResolver sr = [](auto s) { return std::nullopt; };

    RiftAbilitiesRuntime::Execute(pack, ctx, hooks, sr);

    // 5. Assertions
    assert(WORLD.get(enemy1)->hp < 100.f && "Close enemy should take damage");
    assert(WORLD.get(enemy2)->hp == 100.f && "Far enemy should be safe");
    std::cout << ">>> Solar Burst Logic Validated.\n";
}

void Test_RiftStep_NativeShim() {
    std::cout << "\n>>> TEST: RiftStep (Native Handler Shim) <<<\n";

    // 1. Setup World
    WORLD.entities.clear();
    uint32_t player = WORLD.spawn({ 10,10,0 }, "Player");

    // 2. Register Native Handler
    // This connects the Generic Runtime to your Specific RiftStep.hpp
    RiftAbilitiesRuntime::RegisterNativeHandler("RiftStep",
        [](const RiftAbilities::AbilityDef& def,
            const RiftAbilitiesRuntime::ExecCtx& ctx,
            const RiftAbilities::Hooks& H,
            const RiftAbilitiesRuntime::StatusResolver& sr) -> bool
        {
            // Convert Runtime Context to RiftStep Context
            RiftAbilities::Player::Riftstep::ExecuteContext rsCtx;
            rsCtx.eid = ctx.caster;
            rsCtx.from = H.get_actor_pos(ctx.caster);

            // Use aimDir if provided, else use actor forward
            if (ctx.aimDir) rsCtx.dir = *ctx.aimDir;
            else rsCtx.dir = H.get_actor_forward(ctx.caster);

            rsCtx.maxRange = 6.0f; // Could pull this from 'def' if we wanted data-driven range

            // Call the Native Logic
            auto result = RiftAbilities::Player::Riftstep::Execute(rsCtx);

            std::cout << "   [Native] RiftStep Calculated: "
                << "From(" << result.from.x << "," << result.from.y << ") "
                << "To(" << result.to.x << "," << result.to.y << ")\n";

            return true;
        });

    // 3. Construct Ability Data
    RiftAbilities::AbilityDef step{};
    step.id_hash = 200;
    step.name = "Void Walk";
    step.native.enabled = true;
    step.native.handler_name = "RiftStep"; // Matches registration string

    RiftAbilities::AbilityPack pack;
    pack.by_id[200] = step;

    // 4. Execute
    RiftAbilitiesRuntime::ExecCtx ctx{};
    ctx.caster.v = player;
    ctx.abilityId = 200;
    // Let's explicitly aim East (+X)
    ctx.aimDir = RF::Vec3{ 1.0f, 0.0f, 0.0f };

    auto hooks = CreateMockHooks();
    RiftAbilitiesRuntime::StatusResolver sr = [](auto s) { return std::nullopt; };

    RiftAbilitiesRuntime::Execute(pack, ctx, hooks, sr);

    std::cout << ">>> RiftStep Native Bridge Validated.\n";
}

void Test_ChainLightning_Complex() {
    std::cout << "\n>>> TEST: Chain Lightning (Multi-Jump) <<<\n";

    WORLD.entities.clear();
    uint32_t player = WORLD.spawn({ 0,0,0 }, "Player");

    // Line of enemies: 0 -> 4 -> 8 -> 12
    uint32_t e1 = WORLD.spawn({ 4,0,0 }, "Enemy1");
    uint32_t e2 = WORLD.spawn({ 8,0,0 }, "Enemy2");
    uint32_t e3 = WORLD.spawn({ 12,0,0 }, "Enemy3");

    RiftAbilities::AbilityDef chain{};
    chain.id_hash = 300;
    chain.name = "Chain Lightning";
    chain.tuning.scalarVsBase = 100.0f;
    chain.tuning.bundle.shock = 1.0f;

    // Chain settings
    chain.chain.max_jumps = 2; // Hits 3 targets total (Initial + 2 jumps)
    chain.chain.range_m = 5.0f;
    chain.chain.falloff = { 1.0f, 0.5f, 0.25f }; // 100%, 50%, 25% damage

    // Variant: ProjectileChain
    RiftAbilities::VariantDef var{};
    var.kind = RiftAbilities::DeliveryKind::ProjectileChain;
    var.range_m = 20.0f;
    chain.variants["All"] = var;

    RiftAbilities::AbilityPack pack;
    pack.by_id[300] = chain;

    RiftAbilitiesRuntime::ExecCtx ctx{};
    ctx.caster.v = player;
    ctx.abilityId = 300;
    ctx.aimDir = RF::Vec3{ 1, 0, 0 }; // Aim at first enemy

    auto hooks = CreateMockHooks();
    RiftAbilitiesRuntime::StatusResolver sr = [](auto s) { return std::nullopt; };

    RiftAbilitiesRuntime::Execute(pack, ctx, hooks, sr);

    // Verify chain falloff
    MockEntity* m1 = WORLD.get(e1);
    MockEntity* m2 = WORLD.get(e2);
    MockEntity* m3 = WORLD.get(e3);

    // e1 takes 100, e2 takes 50, e3 takes 25
    assert(m1->hp == 0.0f);   // 100 - 100
    assert(m2->hp == 50.0f);  // 100 - 50
    assert(m3->hp == 75.0f);  // 100 - 25

    std::cout << ">>> Chain Lightning Logic Validated.\n";
}

// -----------------------------------------------------------------------------
// BENCHMARK
// -----------------------------------------------------------------------------
void RunBenchmark() {
    std::cout << "\n>>> BENCHMARK: PBAoE Stress Test <<<\n";
    WORLD.entities.clear();
    uint32_t player = WORLD.spawn({ 0,0,0 }, "Player");

    // Spawn 1000 entities in random spots
    for (int i = 0; i < 1000; ++i) {
        float x = (rand() % 20) - 10.f;
        float y = (rand() % 20) - 10.f;
        WORLD.spawn({ x,y,0 }, "Mob");
    }

    RiftAbilities::AbilityDef solar{};
    solar.id_hash = 100;
    solar.name = "Bench Burst";
    solar.tuning.scalarVsBase = 10.0f;
    RiftAbilities::VariantDef var{};
    var.kind = RiftAbilities::DeliveryKind::PBAoE;
    var.radius_m = 10.0f; // Big radius
    solar.variants["All"] = var;

    RiftAbilities::AbilityPack pack;
    pack.by_id[100] = solar;

    RiftAbilitiesRuntime::ExecCtx ctx{};
    ctx.caster.v = player;
    ctx.abilityId = 100;
    ctx.weaponClass = "All";

    auto hooks = CreateMockHooks();
    // Disable logging for benchmark speed
    hooks.apply_damage = [](auto, auto, auto) { /* fast no-op */ };

    auto start = std::chrono::high_resolution_clock::now();

    int iterations = 1000;
    for (int i = 0; i < iterations; ++i) {
        RiftAbilitiesRuntime::Execute(pack, ctx, hooks, [](auto) { return std::nullopt; });
    }

    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> ms = end - start;

    std::cout << "Executed " << iterations << " massive AoE casts in " << ms.count() << "ms\n";
    std::cout << "Average: " << (ms.count() / iterations) << "ms per cast.\n";
}

int main() {
    Test_SolarBurst_DataDriven();
    Test_RiftStep_NativeShim();
    Test_ChainLightning_Complex();
    RunBenchmark();
    return 0;
}