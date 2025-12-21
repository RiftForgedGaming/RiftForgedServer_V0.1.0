// RiftShard_QueryMapping_Test.cpp
#include "pch.h"
#include "include/RiftShard/ShardWorld.hpp"
#include "include/RiftShard/Config.hpp"

#include <cstdio>
#include <cstdlib>
#include <cmath>

static void REQUIRE(bool ok, const char* msg) {
    if (!ok) {
        std::printf("FAIL: %s\n", msg);
        std::exit(1);
    }
}

static void Test_CapsuleSweep_HitsEntity()
{
    using namespace rshard;

    WorldConfig cfg{};
    cfg.cellMeters = 512.0f;
    cfg.haloMeters = 24.0f;

    ShardWorld world{};
    world.init(cfg);

    // Spawn two capsules on same z, close enough to hit when swept.
    RF::Transform a{};
    a.px = 10.f; a.py = 10.f; a.pz = 10.f;

    RF::Transform b{};
    b.px = 14.f; b.py = 10.f; b.pz = 10.f; // 4m ahead in X (tweak if your capsule radius differs)

    const std::uint32_t eidA = 6001;
    const std::uint32_t eidB = 6002;
    world.addCapsule(eidA, a);
    world.addCapsule(eidB, b);

    // Sweep a capsule along +X across B.
    CapsuleSweepWorldQuery q{};
    q.fromW = RF::Vec3{ 10.f, 10.f, 10.f };
    q.toW = RF::Vec3{ 20.f, 10.f, 10.f };

    // Must match ShardWorld.cpp constants:
    q.radius = 0.75f;
    q.halfHeight = 0.5f * 1.50f;

    q.ignoreEid = eidA; // don't hit self

    CapsuleSweepWorldHit h{};
    const bool ok = world.capsuleSweepWorld(q, h);
    REQUIRE(ok, "capsuleSweepWorld returned false");
    REQUIRE(h.hit, "capsuleSweepWorld: hit=false");
    REQUIRE(h.eid == eidB, "capsuleSweepWorld: expected to hit eidB");

    std::printf("[OK] CapsuleSweep hits entity: hitEid=%u frac=%.3f\n", h.eid, h.fraction);
}


void Run_RiftShard_QueryMapping_Tests()
{
    (Test_CapsuleSweep_HitsEntity);
}
