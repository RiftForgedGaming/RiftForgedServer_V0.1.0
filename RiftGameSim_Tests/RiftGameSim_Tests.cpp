#include "pch.h"
#include "include/RiftGameSim/RiftGameSim.hpp"
#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftParticles/RiftParticles.hpp"
#include "include/RiftElements/RiftElements.hpp"
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftCombat/RiftCombat.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"
#include <iostream>
#include <map>
#include <iomanip>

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

    // 2. Setup Physics Backend (The proper way via API)
    auto phys_impl = RiftPhys::MakeBulletPhysics();
    phys_impl->init();

    // 3. Setup Terrain (Required for World.init)
    rterrain_bullet::RiftTerrain terrain;
    rterrain_bullet::TerrainConfig tcfg{}; // Default/Empty for test
    terrain.init(tcfg);

    // 4. Setup World
    RF::World::Config wcfg{};
    RF::World::RiftWorld world;
    world.init(wcfg, *phys_impl, terrain); // Dereference unique_ptr to get interface ref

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

    RF::PlayerCreateParams pcp;
    pcp.name = "Architect";
    pcp.owner_id = 1;
    RF::EntityID player = state.create_player(pcp);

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
    std::cout << "  Post-Synthesis: SOL=" << wallet->shards[(int)RiftParticles::Particle::SOL] << ", GLA=" << wallet->shards[(int)RiftParticles::Particle::GLA] << "\n";

    CHECK(status == RiftParticles::SynthesizeStatus::OK);
    CHECK_EQ(wallet->shards[(int)RiftParticles::Particle::SOL], 8);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 2] COMBAT REGEN & REMAINDER ACCUMULATION\n";
    RF::Combat::Config combatCfg;
    combatCfg.hpRegenOOC = 0.10f; // 10% per second

    auto* stats = state.ecs().get<RF::ECS::StatsComponent>(player);
    auto* combat = state.get_combat_mut(player);

    stats->maxHealth = 100;
    stats->health = 50;
    combat->hpRemainder = 0.0f;
    combat->state = RF::ECS::CombatState::OutOfCombat;

    std::cout << "  Initial State: HP=" << stats->health << "/" << stats->maxHealth << " (OOC)\n";

    // Simulate 180Hz tick (dt = 0.0055s)
    float dt_180hz = 1.0f / 180.0f;
    std::cout << "  Simulating 180Hz tick (dt=" << dt_180hz << "s)...\n";

    RF::Combat::CombatLogic::Tick(dt_180hz, combatCfg, *stats, *combat);

    // Expected gain per tick: 100 * 0.10 * 0.0055 = 0.055 HP
    std::cout << "  Tick Result: HP=" << stats->health << " | Remainder=" << combat->hpRemainder << "\n";
    CHECK_EQ(stats->health, 50); // Should still be 50 because 0.055 < 1.0
    CHECK(combat->hpRemainder > 0.054f);

    // Simulate enough ticks to gain 1 full HP (Approx 19 ticks)
    std::cout << "  Simulating 20 consecutive ticks...\n";
    for (int i = 0; i < 20; ++i) RF::Combat::CombatLogic::Tick(dt_180hz, combatCfg, *stats, *combat);

    std::cout << "  Post-20 Ticks: HP=" << stats->health << " | Remainder=" << combat->hpRemainder << "\n";
    CHECK(stats->health > 50); // Remainder buffer should have pushed it to 51
    CHECK(combat->hpRemainder < 1.0f);

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 3] COMBAT STATE TRANSITION\n";
    std::cout << "  Entering Combat...\n";
    RF::Combat::CombatLogic::EnterCombat(*combat);
    CHECK(combat->state == RF::ECS::CombatState::InCombat);
    std::cout << "  State: " << (combat->state == RF::ECS::CombatState::InCombat ? "IN_COMBAT" : "OUT_OF_COMBAT") << "\n";

    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 4] SIMULATION FLUSH\n";
    std::cout << "  Executing Sim Tick...\n";
    sim.tick(RF::Tick(1), 0.016f);
    // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 5] CROSS-FREQUENCY EQUIVALENCE TEST\n";

    struct SimRunner {
        RF::ECS::StatsComponent stats;
        RF::ECS::CombatComponent combat;
    };

    SimRunner sim180, sim60, sim20;
    SimRunner* runners[] = { &sim180, &sim60, &sim20 };
    float frequencies[] = { 180.0f, 60.0f, 20.0f };

    // Initial State Alignment
    for (auto* r : runners) {
        r->stats.maxHealth = 1000;
        r->stats.health = 500;
        r->stats.isAlive = true;
        r->combat.hpRemainder = 0.0f;
        r->combat.state = RF::ECS::CombatState::OutOfCombat;
    }

    // Set a predictable regen rate
    combatCfg.hpRegenOOC = 0.05f; // 5% per second (Expected gain: 50.0 HP exactly over 1s)

    for (int i = 0; i < 3; ++i) {
        float freq = frequencies[i];
        float dt = 1.0f / freq;
        int ticks = static_cast<int>(freq);

        for (int t = 0; t < ticks; ++t) {
            // FIX: Removed the duplicate 'stats' argument
            RF::Combat::CombatLogic::Tick(dt, combatCfg, runners[i]->stats, runners[i]->combat);
        }
    }

    std::cout << "  [180Hz] HP: " << sim180.stats.health << " | Remainder: " << sim180.combat.hpRemainder << "\n";
    std::cout << "  [ 60Hz] HP: " << sim60.stats.health << " | Remainder: " << sim60.combat.hpRemainder << "\n";
    std::cout << "  [ 20Hz] HP: " << sim20.stats.health << " | Remainder: " << sim20.combat.hpRemainder << "\n";

    // ASSERTIONS: All must land on exactly 550 HP
    CHECK_EQ(sim180.stats.health, 550);
    CHECK_EQ(sim60.stats.health, 550);
    CHECK_EQ(sim20.stats.health, 550);

    // Epsilon check for float drift during accumulation
    float epsilon = 0.0001f;
    CHECK(std::abs(sim180.combat.hpRemainder - sim60.combat.hpRemainder) < epsilon);
    CHECK(std::abs(sim60.combat.hpRemainder - sim20.combat.hpRemainder) < epsilon);

    // -------------------------------------------------------------------------
// -------------------------------------------------------------------------
// -------------------------------------------------------------------------
   // -------------------------------------------------------------------------
    std::cout << "\n[PHASE 6] PHYSICS OVERLAP & RESOLUTION TEST\n";

    // 1. Setup entities in ECS (Radii = 0.35m)
    RF::PlayerCreateParams pA_p; pA_p.name = "A"; pA_p.initial_transform = { 0.0f, 0.0f, 0.0f, 0.0f };
    RF::EntityID entA = state.create_player(pA_p);

    RF::PlayerCreateParams pB_p; pB_p.name = "B"; pB_p.initial_transform = { 0.1f, 0.0f, 0.0f, 0.0f };
    RF::EntityID entB = state.create_player(pB_p);

    const RF::Vec3 world_origin = world.originW();

    // Helper to spawn via the Bridge using the Interface unique_ptr
    auto spawn_in_bullet = [&](RF::EntityID id, RF::Vec3 worldPos) {
        RF::PhysicsBullet::PhysicsSpawnDesc spawn;
        spawn.position = { worldPos.x - world_origin.x, worldPos.y - world_origin.y, worldPos.z - world_origin.z };
        spawn.yaw = 0.0f;
        spawn.centerOffsetLocal = { 0, 0.75f, 0 }; // Pivot to center

        // FIX: Cast 0 to proper Enum, pass phys_impl unique_ptr
        RF::PhysicsBullet::CreateCapsuleBody(*phys_impl, id, spawn,
            0.35f, 0.75f, 1.0f, RF::Physics::MaterialId::Default, true, false, false);

        world.BindPhysicsEntity(id, id);
        };

    spawn_in_bullet(entA, { 0.0f, 0.0f, 0.0f });
    spawn_in_bullet(entB, { 0.1f, 0.0f, 0.0f });

    // 3. Step Physics (Simulates overlap resolution)
    // world.tick calls phys_impl->step(dt) internally
    world.tick(1.0f / 180.0f);

    // 4. Sync Result: Physics -> State
    auto sync_back = [&](RF::EntityID id) {
        RF::PhysicsBullet::Pose bulletPose;
        if (RF::PhysicsBullet::GetPose(*phys_impl, id, bulletPose)) {
            RF::Transform tf;
            state.get_transform(id, tf);

            tf.px = (float)(bulletPose.px + world_origin.x);
            tf.py = (float)(bulletPose.py + world_origin.y);
            tf.pz = (float)(bulletPose.pz + world_origin.z);
            tf.yaw = bulletPose.yaw;

            state.set_transform(id, tf);
        }
        };

    sync_back(entA);
    sync_back(entB);

    // 5. Verification
    RF::Transform tfA, tfB;
    state.get_transform(entA, tfA);
    state.get_transform(entB, tfB);

    float dx = (float)tfA.px - (float)tfB.px;
    float dz = (float)tfA.pz - (float)tfB.pz;
    float finalDist = std::sqrt(dx * dx + dz * dz);

    std::cout << "  Resolved Distance: " << finalDist << "m\n";

    // Radii 0.35 + 0.35 = 0.7. Overlap was 0.1. One tick must move them.
    CHECK(finalDist > 0.1001f);
    if (gFails == 0) {
        std::cout << "\nALL DETERMINISTIC TESTS PASSED\n";
        return 0;
    }

    std::cout << "\nTEST FAILURES: " << gFails << "\n";
    return 1;
}