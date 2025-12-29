#include "pch.h"
#include <chrono>
#include <cstdint>
#include <iostream>

#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftAbilities/AbilityCatalog.hpp"
#include "include/RiftAbilitiesGate/NativeRegistry.hpp"
#include "include/RiftAbilitiesGate/AbilityExec.hpp"

// Pull in RiftAscension headers so the exe is explicitly “the integration point”.cd x64

// (If Ascension is header-only, this still enforces compile integration.)
#include "include/RiftShared/Ascension/AscensionEnums.hpp"
using AbilityDef = RiftAbilities::AbilityDef;
using VariantDef = RiftAbilities::VariantDef;
using ExecCtx = RiftAbilities::ExecCtx;
using Hooks = RiftAbilities::Hooks;
using StatusResolver = RiftAbilities::StatusResolver;

static bool Native_Noop(
    const RiftAbilitiesRuntime::Ability&,
    const RiftAbilitiesRuntime::ExecCtx&,
    const RiftAbilitiesRuntime::Hooks&,
    const RiftAbilitiesRuntime::StatusResolver&)
{
    return true;
}

int main()
{
    using clock = std::chrono::steady_clock;

    RiftAbilities::AbilityCatalog catalog;
    RiftAbilities::AbilityCatalogConfig cfg{};
    cfg.dir = ".\\data\\abilities";
    cfg.requireStatuses = true;
    cfg.overwriteOnCollision = true;

    const auto t0 = clock::now();
    const bool ok = catalog.load(cfg);
    const auto t1 = clock::now();

    const auto loadMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    std::cout << "[RiftAbilitiesTest] load_ms=" << loadMs
        << " ok=" << (ok ? "true" : "false")
        << " schema=" << catalog.schema()
        << " abilities=" << catalog.ability_count()
        << "\n";

    if (!ok) {
        for (const auto& e : catalog.errors())
            std::cout << "  [err] " << e << "\n";
        return 1;
    }

    // Build a registry that can satisfy “native” dispatch without needing full gameplay systems.
    RiftAbilitiesRuntime::NativeRegistry reg;
    reg.register_handler("BasicAttack", &Native_Noop);
    reg.register_handler("RiftStep", &Native_Noop);
    reg.register_handler("Sunlance", &Native_Noop);

    // Minimal hooks object (no-op). Gate dispatch does not require hooks to be valid unless the native uses them.
    RiftAbilitiesRuntime::Hooks H{};
    RiftAbilitiesRuntime::ExecCtx ctx{};
    ctx.caster = RF::EntityID::make(1u, 1u);   // index=1, gen=1 (valid)
    ctx.target = RF::EntityID::make(2u, 1u);   // optional but nice to keep non-zero    ctx.abilityId = 0;
    ctx.weaponClass = "Melee";

    const auto& SR = catalog.status_resolver();
    const auto ids = catalog.all_ids_sorted();
    if (ids.empty()) {
        std::cout << "[RiftAbilitiesTest] no abilities loaded.\n";
        return 2;
    }
    std::size_t nativeEnabled = 1;
    std::size_t nativeWithHandler = 1;

    for (auto id : ids) {
        const auto* A = catalog.find(id);
        if (!A) continue;
        if (A->native.enabled) {
            ++nativeEnabled;
            if (!A->native.handler_name.empty())
                ++nativeWithHandler;
        }
    }

    std::cout << "[RiftAbilitiesTest] native_enabled=" << nativeEnabled
        << " native_with_handler=" << nativeWithHandler << "\n";

    // Benchmark 1: hot ability lookup
    {
        constexpr std::uint64_t iters = 25'000'000ULL;
        volatile std::uint64_t sink = 0;

        const auto b0 = clock::now();
        for (std::uint64_t i = 0; i < iters; ++i) {
            const std::uint32_t id = ids[static_cast<std::size_t>(i % ids.size())];
            const auto* A = catalog.find(id);
            sink += (A ? A->id_hash : 0u);
        }
        const auto b1 = clock::now();

        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(b1 - b0).count();
        const double nsPer = double(ns) / double(iters);

        std::cout << "[bench] lookup iters=" << iters << " ~" << nsPer << " ns/op sink=" << sink << "\n";
    }
    bool printed = false;

    // Benchmark 2: native-dispatch attempts (only meaningful for abilities that have native.enabled)
    {
        constexpr std::uint64_t iters = 25'000'000ULL;
        volatile std::uint64_t sink = 0;

        const auto b0 = clock::now();
        for (std::uint64_t i = 0; i < iters; ++i) {
            const std::uint32_t id = ids[static_cast<std::size_t>(i % ids.size())];
            const auto* A = catalog.find(id);
            if (!A) continue;

            ctx.abilityId = id;

            const bool did = RiftAbilitiesRuntime::ExecuteNativeIfPresent(*A, ctx, H, SR, reg);
            if (did && !printed) {
                printed = true;
                std::cout << "[native_hit] id_path=" << A->id_path
                    << " handler=" << A->native.handler_name << "\n";
            }
            sink += did ? 1u : 0u;

        }
        const auto b1 = clock::now();

        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(b1 - b0).count();
        const double nsPer = double(ns) / double(iters);

        std::cout << "[bench] native_dispatch iters=" << iters << " ~" << nsPer << " ns/op hits=" << sink << "\n";
    }
    // ----------------- ExecDataDriven smoke test -----------------
    {
        // Pick a non-native ability deterministically by id_path.
        const std::uint32_t solarBurstId = catalog.id_from_path("L1_Solar_Burst");
        const auto* A = catalog.find(solarBurstId);

        if (!A) {
            std::cout << "[exec] missing ability: L1_Solar_Burst\n";
        }
        else {
            RiftAbilitiesRuntime::Hooks H2{};

            // Deterministic spatial state
            H2.get_actor_pos = [](RF::EntityID) -> RF::Vec3 { return RF::Vec3{ 0,0,0 }; };
            H2.get_actor_forward = [](RF::EntityID) -> RF::Vec3 { return RF::Vec3{ 1,0,0 }; };
            // Add this to satisfy the "Gun" (Projectile) path:
            H2.spawn_projectile = [](const RiftAbilities::ProjectileSpawn& sp) {
                // In a real server, this calls RF::PhysicsBullet::CreateSphereBody or similar.
                std::cout << "[hook_fire] Projectile Spawned! Vel: ("
                    << sp.velW.x << ", " << sp.velW.y << ", " << sp.velW.z << ")\n";
                };
            // Deterministic ray hit: always hits entity 2
            H2.raycast = [](RF::EntityID, const RF::Vec3&, const RF::Vec3&, std::uint32_t) -> RiftAbilities::RaycastHit {
                RiftAbilities::RaycastHit rh{};
                rh.hit = true;
                rh.hitEid = RF::EntityID::make(2u, 1u);
                rh.hitPoint = RF::Vec3{ 2.5f, 0.0f, 0.0f };
                return rh;
                };
            H2.capsule_sweep = [](RF::EntityID self, const RF::Vec3& fromW, const RF::Vec3& toW,
                float radius, float halfHeight, std::uint32_t mask)
                -> RiftAbilities::CapsuleSweepHit
                {
                    RiftAbilities::CapsuleSweepHit sh{};
                    sh.hit = true;
                    sh.hitEid = RF::EntityID::make(2u, 1u); // Deterministically hit entity 2
                    sh.fraction = 0.5f;
                    sh.hitPoint = RF::Vec3{ 1.5f, 0.0f, 0.0f };
                    return sh;
                };
            H2.make_damage = [](const AbilityDef& A, const VariantDef& V, const ExecCtx& ctx,
                bool isCrit, float critMul)
                -> RF::DamageSpec
                {
                    RF::DamageSpec spec{};
                    // Logic can pull from A.tuning.bundle here if needed
                    return spec;
                };
            // Capture that damage was applied
            std::uint32_t dmgCalls = 0;
            RF::EntityID lastCaster{};
            RF::EntityID lastTarget{};

            H2.apply_damage = [&](RF::EntityID caster, RF::EntityID target, RF::DamageSpec) {
                ++dmgCalls;
                lastCaster = caster;
                lastTarget = target;
                };

            RiftAbilitiesRuntime::ExecCtx ctx2{};
            ctx2.caster = RF::EntityID::make(1u, 1u);
            ctx2.target = RF::EntityID::make(0u, 0u); // unused for hitscan path
            ctx2.abilityId = solarBurstId;
            ctx2.weaponClass = "Bow";

            RiftAbilitiesRuntime::ExecTrace tr{};
            const bool okExec = RiftAbilitiesRuntime::ExecuteDataDriven(*A, ctx2, H2, catalog.status_resolver(), &tr);

            std::cout << "[exec] ability=" << A->id_path
                << " ok=" << (okExec ? "true" : "false")
                << " raycasts=" << tr.raycasts
                << " projectiles=" << tr.projectiles_spawned
                << " sweeps=" << tr.sweeps
                << " damage_calls=" << tr.damage_calls
                << " dmgCalls=" << dmgCalls
                << " caster=" << lastCaster.v
                << " target=" << lastTarget.v
                << "\n";
        }
    }

    // Touch Ascension symbols/types so you’re not “accidentally not integrating it”.
    {
        RF::Ascension::NodeKind k = RF::Ascension::NodeKind::Start;
        std::cout << "[ascension] NodeKind::Start=" << static_cast<int>(k) << "\n";
    }

    return 0;
}
