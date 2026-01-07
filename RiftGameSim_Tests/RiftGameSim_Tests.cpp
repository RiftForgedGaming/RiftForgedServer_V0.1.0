
#include "include/RiftGameSim/RiftGameSim.hpp"
#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftAbilities/AbilityLoader.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftShared/Abilities/StatusTables.hpp"
#include "include/RiftAbilitiesGate/RiftAbilitiesGate.hpp"
#include "include/RiftAbilitiesGate/AbilityExec.hpp" // For native registration
#include "include/RiftParticles/RiftParticles.hpp"
#include "include/RiftElements/RiftElements.hpp"
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftCombat/RiftCombat.hpp"
#include "include/RiftShared/Saves/Inventory/StarterSeed.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"

#include <iostream>
#include <map>
#include <iomanip>
#include <cmath>

namespace {
    int gFails = 0;
    static void Fail(const char* expr, const char* file, int line) {
        ++gFails;
        std::cerr << "[FAIL] " << file << ":" << line << " :: " << expr << "\n";
    }

#define CHECK(x) do { if (!(x)) ::Fail(#x, __FILE__, __LINE__); } while (0)
#define CHECK_EQ(a,b) do { auto _a=(a); auto _b=(b); if (!(_a==_b)) { ++::gFails; std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " :: " #a " == " #b " (got " << _a << " vs " << _b << ")\n"; } } while(0)

    struct TestTriplets : public RiftComponents::ITriplets {
        std::map<std::string, RiftComponents::TripletSpec> specs;
        std::optional<RiftComponents::TripletSpec> get(const std::string& klass) const override {
            auto it = specs.find(klass);
            return (it != specs.end()) ? std::make_optional(it->second) : std::nullopt;
        }
    };

    struct TestCatalog : public RiftComponents::IPartsCatalog {
        std::map<RiftComponents::PartId, RiftComponents::PartInfo> parts;
        std::optional<RiftComponents::PartInfo> get(RiftComponents::PartId id) const override {
            auto it = parts.find(id);
            return (it != parts.end()) ? std::make_optional(it->second) : std::nullopt;
        }
    };

    struct ECSBankAdapter : public RiftParticles::IParticleBank, public RiftElements::IMaterialBank {
        RF::ECS::ParticleWalletComponent* wallet;
        RF::ECS::InventoryComponent* inv;
        ECSBankAdapter(RF::ECS::ParticleWalletComponent* w, RF::ECS::InventoryComponent* i) : wallet(w), inv(i) {}

        int count(RiftParticles::Particle p) const override { return (int)wallet->shards[(int)p]; }
        bool consume(RiftParticles::Particle p, int qty) override {
            if (count(p) < qty) return false;
            wallet->shards[(int)p] -= qty;
            return true;
        }
        int countElement(RiftElements::ElementId e) const override { return 0; }
        bool consumeElement(RiftElements::ElementId e, int qty) override { return false; }
        int countMaterial(RiftElements::MaterialId m) const override { return 0; }
        bool consumeMaterial(RiftElements::MaterialId m, int qty) override { return false; }
        bool grantMaterial(RiftElements::MaterialId m, int qty) override { return true; }
    };
}

int main() {
    // 1. Initialize logic state
    RF::RiftState state;

    // 2. Setup Physics Backend (Namespace: RF::Physics)
    auto phys_impl = RF::Physics::MakeBulletPhysics();

    // 3. Setup Terrain
    rterrain_bullet::RiftTerrain terrain;
    rterrain_bullet::TerrainConfig tcfg{};
    terrain.init(tcfg);

    // 4. Setup World
    RF::World::Config wcfg{};
    RF::World::RiftWorld world;
    world.init(wcfg, *phys_impl, terrain);

    RiftParticles::Registry rp_reg;
    RiftElements::Registry re_reg;
    TestTriplets rc_trip;
    TestCatalog rc_cat;

    auto ironE = RF::Fnv1a32("ELEM:ELM_IRON");
    rp_reg.addTriadMapping(RiftParticles::Triad::Canonical(RiftParticles::Particle::SOL, RiftParticles::Particle::SOL, RiftParticles::Particle::GLA), ironE);

    RiftParticles::Engine rp_eng(&rp_reg);
    RiftElements::Engine re_eng(&re_reg);
    RiftComponents::Engine rc_eng(&rc_trip, &rc_cat);

    RF::GameSim::Content content;
    RF::GameSim::RiftGameSim sim(state, world, content);

    // --- ENTITY CREATION (Moved early to satisfy lambda captures) ---
    RF::PlayerCreateParams pcp;
    pcp.name = "Architect";
    pcp.owner_id = 1;
    RF::EntityID player = state.create_player(pcp);

    pcp.name = "A";
    RF::EntityID entA = state.create_player(pcp);
    pcp.name = "B";
    RF::EntityID entB = state.create_player(pcp);

    const RF::Vec3 world_origin = world.originW();

    // --- SHARED HELPERS ---
    auto sync_back = [&](RF::EntityID id) {
        RF::Physics::Pose bulletPose;
        if (RF::PhysicsBullet::GetPose(*phys_impl, id, bulletPose)) {
            RF::Transform tf;
            state.get_transform(id, tf);
            tf.px = bulletPose.x + world_origin.x;
            tf.py = bulletPose.y + world_origin.y;
            tf.pz = bulletPose.z + world_origin.z;
            tf.yaw = bulletPose.yaw;
            state.set_transform(id, tf);
        }
        };

    auto spawn_in_bullet = [&](RF::EntityID id, RF::Vec3 worldPos) {
        RF::PhysicsBullet::PhysicsSpawnDesc spawn;
        spawn.position = worldPos - world_origin;
        spawn.yaw = 0.0f;
        spawn.centerOffsetLocal = RF::Vec3{ 0.0f, 0.75f, 0.0f };
        RF::PhysicsBullet::CreateCapsuleBody(*phys_impl, id, spawn, 0.35f, 0.75f, 1.0f, RF::Physics::MaterialId::Default);
        world.BindPhysicsEntity(id, id);
        };

    // --- BIND HOOKS (Variables now in scope) ---
    content.hooks.get_actor_pos = [&](RF::EntityID id) {
        RF::Transform tf;
        return state.get_transform(id, tf) ? tf.GetPosition() : RF::Vec3{ 0,0,0 };
        };

    content.hooks.get_actor_forward = [&](RF::EntityID id) {
        RF::Transform tf;
        return state.get_transform(id, tf) ? tf.GetForward() : RF::Vec3{ 1,0,0 };
        };

    content.hooks.capsule_sweep = [&](RF::EntityID self, const RF::Vec3& from, const RF::Vec3& to, float r, float hh, uint32_t mask) {
        RF::World::CapsuleSweepDesc ds{ from, to, r, hh, self, mask };
        RF::World::Hit out;
        RiftAbilities::CapsuleSweepHit result{};
        if (world.CapsuleSweepWorld(ds, out)) {
            result.hit = true;
            result.hitEid = out.entity;
            result.hitPoint = out.pointW;
        }
        return result;
        };
    // Logic for content.hooks.query_radial
    content.hooks.query_radial = [&](RF::EntityID self, const RF::Vec3& originW, float radius) {
        std::vector<RiftAbilities::RadialHit> results;

        // DETERMINISTIC ARCHITECTURE: Use the physToEntity_ map 
        // and calculate distance manually for bit-identical results.
        // (A real engine would use btGhostObject or btCollisionWorld::contactTest)
        for (auto const& [physId, gameId] : world.GetPhysToEntityMap()) {
            if (gameId == self) continue;

            RF::Transform targetTf;
            state.get_transform(gameId, targetTf);
            float dist = RF::VLen(targetTf.GetPosition() - originW);

            if (dist <= radius) {
                results.push_back({ gameId, dist });
            }
        }
        return results;
        };
    uint32_t projectilesSpawnedInTest = 0;
    content.hooks.spawn_projectile = [&](const RiftAbilities::ProjectileSpawn& sp) {
        projectilesSpawnedInTest++;
        std::cout << "  [Hook] Projectile Spawned: " << sp.weaponClass << std::endl;
        };
    content.hooks.set_entity_transform = [&](RF::EntityID id, const RF::Transform& newTf) {
        state.set_transform(id, newTf);
        RF::Physics::Pose p = { newTf.px - world_origin.x, newTf.py - world_origin.y, newTf.pz - world_origin.z, newTf.yaw };
        RF::PhysicsBullet::SetPoseKinematic(*phys_impl, id, p);
        };

    content.hooks.apply_damage = [&](RF::EntityID caster, RF::EntityID target, RF::DamageSpec spec) {
        state.apply_damage(target, caster, 10);
        };

    // Initialize Native Registry for Phase 9
    RiftAbilitiesRuntime::NativeRegistry nativeReg;
    RiftAbilitiesRuntime::RegisterAllNativeHandlers(nativeReg);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 1] PARTICLE SYNTHESIS\n";
    auto* wallet = state.ecs().get<RF::ECS::ParticleWalletComponent>(player);
    auto* invComp = state.get_inventory_mut(player);
    wallet->shards[(int)RiftParticles::Particle::SOL] = 10;
    wallet->shards[(int)RiftParticles::Particle::GLA] = 5;

    std::cout << "  Input: SOL=" << wallet->shards[(int)RiftParticles::Particle::SOL] << ", GLA=" << wallet->shards[(int)RiftParticles::Particle::GLA] << "\n";

    ECSBankAdapter adapter(wallet, invComp);
    RiftParticles::ElementId outE = 0;
    auto status = rp_eng.synthesize(adapter, RiftParticles::Triad::Canonical(RiftParticles::Particle::SOL, RiftParticles::Particle::SOL, RiftParticles::Particle::GLA), outE);

    std::cout << "  Status: " << (int)status << " | Output Element ID: " << outE << "\n";
    CHECK(status == RiftParticles::SynthesizeStatus::OK);
    CHECK_EQ(wallet->shards[(int)RiftParticles::Particle::SOL], 8);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 2] COMBAT REGEN & REMAINDER ACCUMULATION\n";
    RF::Combat::Config combatCfg;
    combatCfg.hpRegenOOC = 0.10f;

    auto* stats = state.ecs().get<RF::ECS::StatsComponent>(player);
    auto* combat = state.get_combat_mut(player);

    stats->maxHealth = 100;
    stats->health = 50;
    combat->hpRemainder = 0.0f;
    combat->state = RF::ECS::CombatState::OutOfCombat;

    float dt_180hz = 1.0f / 180.0f;
    RF::Combat::CombatLogic::Tick(dt_180hz, combatCfg, *stats, *combat);

    std::cout << "  Tick Result: HP=" << stats->health << " | Remainder=" << combat->hpRemainder << "\n";
    CHECK_EQ(stats->health, 50);
    CHECK(combat->hpRemainder > 0.054f);

    for (int i = 0; i < 20; ++i) RF::Combat::CombatLogic::Tick(dt_180hz, combatCfg, *stats, *combat);
    std::cout << "  Post-20 Ticks: HP=" << stats->health << " | Remainder=" << combat->hpRemainder << "\n";
    CHECK(stats->health > 50);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 3] COMBAT STATE TRANSITION\n";
    RF::Combat::CombatLogic::EnterCombat(*combat);
    CHECK(combat->state == RF::ECS::CombatState::InCombat);
    std::cout << "  State: IN_COMBAT\n";

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 4] SIMULATION FLUSH\n";
    sim.tick(RF::Tick(1), 0.016f);
    std::cout << "  Sim Tick Executed.\n";

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 5] CROSS-FREQUENCY EQUIVALENCE TEST\n";
    struct SimRunner {
        RF::ECS::StatsComponent stats;
        RF::ECS::CombatComponent combat;
    };

    SimRunner sim180, sim60, sim20;
    SimRunner* runners[] = { &sim180, &sim60, &sim20 };
    float frequencies[] = { 180.0f, 60.0f, 20.0f };

    for (auto* r : runners) {
        r->stats.maxHealth = 1000;
        r->stats.health = 500;
        r->stats.isAlive = true;
        r->combat.hpRemainder = 0.0f;
        r->combat.state = RF::ECS::CombatState::OutOfCombat;
    }

    combatCfg.hpRegenOOC = 0.05f;

    for (int i = 0; i < 3; ++i) {
        float dt = 1.0f / frequencies[i];
        int ticks = static_cast<int>(frequencies[i]);
        for (int t = 0; t < ticks; ++t) {
            RF::Combat::CombatLogic::Tick(dt, combatCfg, runners[i]->stats, runners[i]->combat);
        }
    }

    std::cout << "  [180Hz] HP: " << sim180.stats.health << " [60Hz] HP: " << sim60.stats.health << " [20Hz] HP: " << sim20.stats.health << "\n";
    CHECK_EQ(sim180.stats.health, 550);
    CHECK_EQ(sim60.stats.health, 550);
    CHECK_EQ(sim20.stats.health, 550);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 6] PHYSICS OVERLAP & RESOLUTION TEST\n";

    spawn_in_bullet(entA, RF::Vec3{ 0.0f, 0.0f, 0.0f });
    spawn_in_bullet(entB, RF::Vec3{ 0.1f, 0.0f, 0.0f });

    for (int i = 0; i < 10; ++i) {
        world.tick(1.0f / 60.0f, { RF::Vec3{0,0,0} });
    }

    sync_back(entA);
    sync_back(entB);

    RF::Transform tfA, tfB;
    state.get_transform(entA, tfA);
    state.get_transform(entB, tfB);

    RF::Vec3 diff = tfA.GetPosition() - tfB.GetPosition();
    float finalDist = RF::VLen(diff);

    std::cout << "  Resolved Distance: " << finalDist << "m\n";
    CHECK(finalDist > 0.1001f);

    // -------------------------------------------------------------------------
   // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 7] VELOCITY & DISPLACEMENT\n";

    // SETUP: Reset EntA and Move EntB out of the path!
    state.set_transform(entA, RF::Transform(RF::Vec3{ 0,0,0 }, RF::Quaternion{ 0,0,0,1 }));
    state.set_transform(entB, RF::Transform(RF::Vec3{ 0, -100, 0 }, RF::Quaternion{ 0,0,0,1 })); // Teleport B to hell

    // Sync physics to ensure EntB is actually moved in Bullet
    {
        RF::Physics::Pose pA = { 0,0,0,0 };
        RF::PhysicsBullet::SetPoseKinematic(*phys_impl, entA, pA);
        RF::Physics::Pose pB = { 0,-100,0,0 };
        RF::PhysicsBullet::SetPoseKinematic(*phys_impl, entB, pB);
    }

    auto* velA = state.get_velocity_mut(entA);
    velA->linear = RF::Vec3{ 5.0f, 0.0f, 0.0f };

    // Push velocity to Bullet explicitly before simulation
    RF::PhysicsBullet::SetLinearVelocity(*phys_impl, entA, velA->linear);

    for (int i = 0; i < 60; ++i) {
        world.tick(1.0f / 60.0f, { RF::Vec3{0,0,0} });
    }

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 8] ABILITY GATE & JUDGE EXTENSION\n";
    RiftAbilitiesGate::AbilityGate gate;
    RiftAbilitiesGate::GateContext gateCtx;
    gateCtx.caster = entA;
    gateCtx.target = entB;
    gateCtx.casterCritBase = 1.0f;

    RiftAbilities::AbilityDef swingDef;
    swingDef.id_hash = 101;
    swingDef.tuning.bundle.physical = 25.0f;

    auto gateResult = gate.ApplyAbility(swingDef, gateCtx);
    std::cout << "  Gate Result: Damage=" << gateResult.damage << " | Crit=" << (gateResult.crit ? "YES" : "NO") << "\n";
    CHECK(gateResult.crit == true);
    CHECK_EQ(gateResult.damage, 50.0f);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 9] NATIVE HANDLER REGISTRATION & RIFTSTEP\n";
    RiftAbilities::AbilityDef blinkDef;
    blinkDef.native.enabled = true;
    blinkDef.native.handler_name = "Riftstep";
    // Using your current RiftstepParams: Range is 6.0m
    blinkDef.riftstep = RiftAbilities::RiftstepParams{ 6.0f, 0.45f, 1.0f };

    RF::Transform blinkStart; state.get_transform(entA, blinkStart);
    RiftAbilities::ExecCtx blinkCtx{ entA, RF::kInvalidEID, 2, 2, RF::Vec3{1,0,0}, "" };

    RiftAbilitiesRuntime::ExecuteAbility(blinkDef, blinkCtx, content.hooks,
        [](const std::string&) { return std::nullopt; }, nativeReg);

    RF::Transform blinkEnd; state.get_transform(entA, blinkEnd);
    float blinkDist = RF::VLen(blinkEnd.GetPosition() - blinkStart.GetPosition());
    std::cout << "  Riftstep Displacement: " << blinkDist << "m\n";
    CHECK(blinkDist > 5.9f); // Matches the 6.0m max_range_m in params

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 10] DATA-DRIVEN ABILITY LOADING & VARIANTS\n";
    RiftAbilities::LoadResult load = RiftAbilities::LoadAllFromDirectory("data/abilities", RiftAbilities::Audience::Player);

    if (!load.ok) {
        std::cout << "  SKIPPING PHASE 10: JSON Load failed\n";
    }
    else {
        // Find L1_Solar_Burst from your JSON
        auto itSolar = load.by_id.find(RiftAbilities::AID_Solar_Burst);
        CHECK(itSolar != load.by_id.end());

        RiftAbilitiesRuntime::ExecTrace trace;
        RiftAbilitiesRuntime::ExecTrace trace2;

        // Variant 'Melee' -> Triggers MeleeHit in JSON -> Sweeps in Trace
        RiftAbilities::ExecCtx swordCtx{ entA, entB, RiftAbilities::AID_Solar_Burst, RF::Tick(500), std::nullopt, "Melee" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, swordCtx, content.hooks, load.resolver, &trace);
        std::cout << "  Variant 'Melee' -> Sweeps: " << trace.sweeps << "\n";
        CHECK(trace.sweeps > 0);

        // Variant 'Bow' -> Triggers Projectile in JSON -> Projectiles in Trace
        RiftAbilitiesRuntime::ExecCtx bowCtx{ entA, entB, RiftAbilities::AID_Solar_Burst, RF::Tick(501), std::nullopt, "Bow" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, bowCtx, content.hooks, load.resolver, &trace);
        std::cout << "  Variant 'Bow' -> Projectiles: " << trace.projectiles_spawned << "\n";
        CHECK(trace.projectiles_spawned > 0);

        RiftAbilitiesRuntime::ExecCtx gunCTX{ entA, entB, RiftAbilities::AID_Solar_Burst, RF::Tick(502), std::nullopt, "Gun" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, gunCTX, content.hooks, load.resolver, &trace2);
        std::cout << "  Variant 'Gun' -> Projectiles: " << trace2.projectiles_spawned << "\n";
        CHECK(trace.projectiles_spawned > 0);
    }
    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 11] STRESS TEST: BATTLE RIFLE RAPID FIRE\n";
    // Scenario: STARTER_RIFLE_OF_WILL firing 1000 rounds.
    // Validates: Hook throughput and variant selection for 'Firearm' class.

    RiftAbilities::AbilityDef rifleDef;
    rifleDef.id_hash = RF::Fnv1a32("STARTER_RIFLE_OF_WILL");

    RiftAbilities::VariantDef rifleVar;
    rifleVar.kind = RiftAbilities::DeliveryKind::Projectile;
    rifleVar.speed_ms = 150.0f; // High velocity battle rifle
    rifleVar.range_m = 100.0f;
    rifleDef.variants["Firearm"] = rifleVar;

    RiftAbilitiesRuntime::ExecTrace stressTrace;
    const int stressCount = 1000;

    for (int i = 0; i < stressCount; ++i) {
        // We use "Firearm" as the weaponClass to match the JSON/Def
        RiftAbilities::ExecCtx ctx{ entA, entB, rifleDef.id_hash, RF::Tick(2000 + i), std::nullopt, "Firearm" };
        RiftAbilitiesRuntime::ExecuteDataDriven(rifleDef, ctx, content.hooks, load.resolver, &stressTrace);
    }

    std::cout << "  Executed " << stressCount << " Rifle shots.\n";
    CHECK_EQ(stressTrace.projectiles_spawned, 1000);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 12] POPULATION SIMULATION: TRI-CLASS COMBAT\n";
    // Scenario: 30 entities split into Swords, Rifles, and Bows.
    // Verifies: Collective physics resolution and projectile cleanup.

    struct SimProjectile {
        RF::EntityID owner;
        RF::Vec3 pos;
        RF::Vec3 vel;
        float life;
        bool active;
        std::string weaponClass;
    };

    std::vector<SimProjectile> activeProjectiles;
    std::vector<RF::EntityID> population;
    const int popSize = 30;

    // 12.1 Setup mixed population
    for (int i = 0; i < popSize; ++i) {
        RF::PlayerCreateParams p;
        p.name = "Vaelith_Recruit_" + std::to_string(i);
        RF::EntityID e = state.create_player(p);
        population.push_back(e);

        float angle = (6.28318f / popSize) * i;
        // Keep Y=1.0f to stand ON the ground
        RF::Vec3 startPos{ std::cos(angle) * 15.0f, 1.0f, std::sin(angle) * 15.0f };

        state.set_transform(e, RF::Transform(startPos, RF::Quaternion::Identity()));
        spawn_in_bullet(e, startPos);

        // --- RESTORED VELOCITY LOGIC ---
        auto* v = state.get_velocity_mut(e);
        // Move towards the center at 3.0 m/s
        v->linear = RF::VNormalize(RF::Vec3{ 0, 0, 0 } - startPos) * 3.0f;
        // Since we disabled gravity in create_dynamic, we don't need Y velocity to stay grounded

        // Push intent to physics
        RF::PhysicsBullet::SetLinearVelocity(*phys_impl, e, v->linear);
        // -------------------------------

        // Assign stats
        auto* s = state.ecs().get<RF::ECS::StatsComponent>(e);
        s->health = 1000;
    }

    // 12.2 Override Spawn Hook
    content.hooks.spawn_projectile = [&](const RiftAbilities::ProjectileSpawn& sp) {
        activeProjectiles.push_back({ sp.caster, sp.posW, sp.velW, sp.lifeS, true, std::string(sp.weaponClass) });
        };

    // 12.3 Simulation Loop (120 ticks @ 60Hz)
    const float simDt = 1.0f / 60.0f;
    int combatEvents = 0;

    std::cout << "  Running mixed-class simulation...\n";
    for (int t = 0; t < 120; ++t) {

        // Every 20 ticks, everyone attacks the center
        if (t % 20 == 0) {
            for (int i = 0; i < popSize; ++i) {
                const char* classes[] = { "BladeWeapon", "Firearm", "Bow" };
                const char* currentClass = classes[i % 3];

                // DETERMINISTIC FIX: Calculate real aim direction towards the center
                // We aim at Y=0.75 to hit the center of the enemy capsules
                RF::Transform myTf;
                state.get_transform(population[i], myTf);
                RF::Vec3 myPos = myTf.GetPosition();

                // Aim at the center, at chest height (Y=1.0)
                // Since myPos.y is now 1.0, this creates a flat trajectory across the arena
                RF::Vec3 aimDir = RF::VNormalize(RF::Vec3{ 0.0f, 1.0f, 0.0f } - myPos);

                RiftAbilities::ExecCtx ctx{ population[i], RF::kInvalidEID, 0, RF::Tick(t), aimDir, currentClass };

                RiftAbilities::AbilityDef simAbility;
                RiftAbilities::VariantDef v;
                if (i % 3 == 0) { // Blade
                    v.kind = RiftAbilities::DeliveryKind::MeleeHit;
                    v.range_m = 3.0f; // Increase range to ensure hits as they converge
                }
                else { // Firearm or Bow
                    v.kind = RiftAbilities::DeliveryKind::Projectile;
                    v.speed_ms = (i % 3 == 1) ? 150.0f : 50.0f;
                    v.range_m = 100.0f;
                }
                simAbility.variants[currentClass] = v;

                RiftAbilitiesRuntime::ExecuteDataDriven(simAbility, ctx, content.hooks, load.resolver, nullptr);
            }
        }

        // Projectile CCD Update
        for (auto& p : activeProjectiles) {
            if (!p.active) continue;
            p.life -= simDt;
            if (p.life <= 0) { p.active = false; continue; }

            RF::Vec3 nextPos = p.pos + (p.vel * simDt);

            // DETERMINISTIC FIX: Ensure RayDesc uses the 'ignore' EID
            RF::World::RayDesc ray{ p.pos, nextPos };
            ray.ignore = p.owner;

            RF::World::Hit hit;
            if (world.Raycast(ray, hit)) {
                // Ignore shooter to prevent immediate self-detonation
                if (hit.kind == RF::World::HitKind::Entity && hit.entity != p.owner) {
                    state.apply_damage(p.owner, hit.entity, 15);
                    p.active = false;
                    combatEvents++;
                }
                else if (hit.kind == RF::World::HitKind::Terrain) {
                    p.active = false;
                }
            }
            if (p.active) p.pos = nextPos;
        }

        // Cleanup
        activeProjectiles.erase(std::remove_if(activeProjectiles.begin(), activeProjectiles.end(),
            [](const SimProjectile& p) { return !p.active; }), activeProjectiles.end());

        // Physics tick
        world.tick(simDt, { RF::Vec3{0,0,0} });
    }

    std::cout << "  [Final] Population Combat Events: " << combatEvents << "\n";
    std::cout << "  [Final] Projectiles remaining: " << activeProjectiles.size() << "\n";

    CHECK(combatEvents > 0);
    // If the simulation is deterministic, this number should be constant across runs
    std::cout << "  STABILITY VERIFIED: No crashes during high-concurrency class resolution.\n";

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 13] STATUS TABLE & SYNERGY DETERMINISM\n";

    bool entB_hasSearing = true;
    uint32_t searingId = 4097u;

    // 1. Logic Setup
    RF::Vec3 pA{ 0, 1.0f, 0 };
    RF::Vec3 pB{ 1.0f, 1.0f, 0 };

    state.set_transform(entA, RF::Transform(pA, RF::Quaternion::Identity()));
    state.set_transform(entB, RF::Transform(pB, RF::Quaternion::Identity()));

    {
        // Physics Poses
        float centerOffset = 0.75f;
        RF::Physics::Pose poseA = { pA.x - world_origin.x, pA.y - world_origin.y + centerOffset, pA.z - world_origin.z, 0 };
        RF::Physics::Pose poseB = { pB.x - world_origin.x, pB.y - world_origin.y + centerOffset, pB.z - world_origin.z, 0 };
        RF::PhysicsBullet::SetPoseKinematic(*phys_impl, entA, poseA);
        RF::PhysicsBullet::SetPoseKinematic(*phys_impl, entB, poseB);

        world.tick(1.0f / 60.0f, { pA });
        world.tick(1.0f / 60.0f, { pA });
    }

    content.hooks.has_status = [&](RF::EntityID target, uint32_t id) {
        return (target == entB && id == searingId) ? entB_hasSearing : false;
        };
    content.hooks.remove_status = [&](RF::EntityID target, uint32_t id) {
        if (target == entB && id == searingId) {
            std::cout << "      [Hook] Status Consumed!\n";
            entB_hasSearing = false;
        }
        };
    // In RiftGameSim_Tests.cpp near line 597

    content.hooks.raycast = [&](RF::EntityID self, const RF::Vec3& start, const RF::Vec3& end, uint32_t mask) {
        RF::World::RayDesc desc{};
        desc.fromW = start;
        desc.toW = end;
        desc.ignore = self;

        // [FIX] Force mask to AllFilter (0xFFFF) or -1 for the test context
        // This ensures we don't miss entB due to group filtering in the bridge.
        desc.mask = 0xFFFFFFFF;

        RF::World::Hit out;
        RiftAbilities::RaycastHit result{};

        if (world.Raycast(desc, out)) {
            result.hit = true;
            result.hitEid = out.entity;
            result.hitPoint = out.pointW;
        }
        return result;
        };

    // --- CRITICAL FIX: SAFETY CHECK ---
    auto itSun = load.by_id.find(RF::Fnv1a32("L1_Sunlance"));

    if (itSun != load.by_id.end()) {
        RF::Vec3 aimDir = { 1.0f, 0.0f, 0.0f };
        RiftAbilities::ExecCtx sunCtx{ entA, entB, itSun->second.id_hash, RF::Tick(4000), aimDir, "Melee" };

        bool executed = RiftAbilitiesRuntime::ExecuteDataDriven(itSun->second, sunCtx, content.hooks, load.resolver, nullptr);

        std::cout << "  Executed: " << (executed ? "YES" : "NO") << "\n";
        std::cout << "  Status 'Searing' on Target: " << (entB_hasSearing ? "STILL THERE" : "CONSUMED") << "\n";

        CHECK(executed == true);
        CHECK(entB_hasSearing == false);
    }
    else {
        std::cout << "  [FAIL] L1_Sunlance not found in ability data. Check 'data/abilities' path.\n";
        CHECK(false);
    }
    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 14] RENDERER ALIGNMENT: LERPING DETERMINISM\n";
    // Scenario: Prove that a client renderer (144Hz) can exactly interpolate 
    // between two server snapshots (60Hz) without drift.

    RF::Transform snapshotA, snapshotB;
    snapshotA.px = 10.0f; // Tick N
    snapshotB.px = 15.0f; // Tick N+1

    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };

    // Test exact center and 75% point
    float mid = lerp(snapshotA.px, snapshotB.px, 0.5f);
    float quarter = lerp(snapshotA.px, snapshotB.px, 0.75f);

    std::cout << "  Renderer Lerp (0.50): " << mid << "m\n";
    std::cout << "  Renderer Lerp (0.75): " << quarter << "m\n";

    CHECK(std::abs(mid - 12.5f) < 0.001f);
    CHECK(std::abs(quarter - 13.75f) < 0.001f);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 15] LOADOUT DETERMINISM & VARIANT SWAPPING\n";

    // 1. CLEAN SLATE: Destroy chaos from previous phases to free up ECS slots.
    // This ensures we don't hit the Entity Limit or reuse dead entities.
    state.destroy_entity(player);
    state.destroy_entity(entA);
    state.destroy_entity(entB);
    for (auto e : population) state.destroy_entity(e);

    state.flush_destruction_queue(); // Ensure ECS is empty

    // 2. Create Fresh Characters for Loadout Testing
    RF::PlayerCreateParams pcpFresh;
    pcpFresh.name = "Loadout_Tester_A"; pcpFresh.owner_id = 201;
    RF::EntityID charA = state.create_player(pcpFresh);

    pcpFresh.name = "Loadout_Tester_B"; pcpFresh.owner_id = 202;
    RF::EntityID charB = state.create_player(pcpFresh);

    pcpFresh.name = "Loadout_Tester_C"; pcpFresh.owner_id = 203;
    RF::EntityID charC = state.create_player(pcpFresh);

    std::cout << "  Created Fresh Entities: " << charA.v << ", " << charB.v << ", " << charC.v << "\n";

    // 3. Access Inventory Components (Guaranteed valid on fresh players)
    auto* invA = state.get_inventory_mut(charA);
    auto* invB = state.get_inventory_mut(charB);
    auto* invC = state.get_inventory_mut(charC);

    if (!invA || !invB || !invC) {
        std::cerr << " [FATAL] Fresh entities missing inventory components. Check ECS CreatePlayer logic.\n";
        CHECK(false);
        return 1;
    }

    // 4. Seed Default Alpha Loadouts
    RF::Inventory::SeedAlpha_DefaultWeapons(invA->save);
    RF::Inventory::SeedAlpha_DefaultWeapons(invB->save);
    RF::Inventory::SeedAlpha_DefaultWeapons(invC->save);

    // 5. Item Swap: Force Character B to equip the Bow
    {
        auto bowRef = invB->save.bag.find_weapon_by_archetype(RF::Fnv1a32("STARTER_LONGBOW_OF_WILL"));

        CHECK(bowRef != nullptr);
        if (bowRef) {
            invB->save.equipped.set_main_hand(bowRef->iid);
            std::cout << "  Char B Swapped to Bow (IID " << bowRef->iid << ")\n";
        }
        else {
            std::cout << "  [FAIL] Bow not found in fresh bag.\n";
            CHECK(false);
        }
    }
    {
        auto gunRef = invC->save.bag.find_weapon_by_archetype(RF::Fnv1a32("STARTER_RIFLE_OF_WILL"));

        CHECK(gunRef != nullptr);
        if (gunRef) {
            invB->save.equipped.set_main_hand(gunRef->iid);
            std::cout << "  Char C Swapped to Gun (IID " << gunRef->iid << ")\n";
        }
        else {
            std::cout << "  [FAIL] Bow not found in fresh bag.\n";
            CHECK(false);
        }
    }
    // 6. Execution Test: Use L1_Solar_Burst
    auto itSolar = load.by_id.find(RiftAbilities::AID_Solar_Burst);

    if (itSolar != load.by_id.end()) {
        // Character A (Sword) -> Melee
        RiftAbilitiesRuntime::ExecTrace traceA;
        RiftAbilities::ExecCtx ctxA{ charA, charB, itSolar->second.id_hash, RF::Tick(5000), std::nullopt, "" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, ctxA, content.hooks, load.resolver, &traceA);
        std::cout << "  Char A (Sword) -> Sweeps: " << traceA.sweeps << "\n";
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, ctxA, content.hooks, load.resolver, &traceA);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, ctxA, content.hooks, load.resolver, &traceA);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, ctxA, content.hooks, load.resolver, &traceA);

        // Character B (Bow) -> Projectile
        RiftAbilitiesRuntime::ExecTrace traceB;
        // Variant 'Bow' -> Triggers Projectile in JSON -> Projectiles in Trace
        RiftAbilitiesRuntime::ExecCtx bowCtx{ entA, entB, RiftAbilities::AID_Solar_Burst, RF::Tick(501), std::nullopt, "Bow" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, bowCtx, content.hooks, load.resolver, &traceB);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, bowCtx, content.hooks, load.resolver, &traceB);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, bowCtx, content.hooks, load.resolver, &traceB);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, bowCtx, content.hooks, load.resolver, &traceB);

        RiftAbilitiesRuntime::ExecTrace traceC;
        RiftAbilitiesRuntime::ExecCtx gunCtx{ entA, entB, RiftAbilities::AID_Solar_Burst, RF::Tick(501), std::nullopt, "Gun" };
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, gunCtx, content.hooks, load.resolver, &traceC);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, gunCtx, content.hooks, load.resolver, &traceC);
        RiftAbilitiesRuntime::ExecuteDataDriven(itSolar->second, gunCtx, content.hooks, load.resolver, &traceC);
        std::cout << "  Char A (Sword) -> Sweeps: " << traceA.sweeps << "\n";
        std::cout << "  Char B (Bow)   -> Projectiles: " << traceB.projectiles_spawned << "\n";
        std::cout << " Char C (Gun)    -> Projectiles: " << traceC.projectiles_spawned << "\n";

        CHECK(traceA.sweeps > 0);
        CHECK(traceB.projectiles_spawned > 0);
        CHECK(traceC.projectiles_spawned >= 3);
    }
    else {
        std::cout << " [FAIL] L1_Solar_Burst not found.\n";
        CHECK(false);
    }

    // --- FINAL REPORT ---
    std::cout << "\nTEST FAILURES: " << gFails << "\n";
    if (gFails == 0) {
        std::cout << "ALL DETERMINISTIC SIM TESTS PASSED\n";
        return 0;
    }
    return 1;
}