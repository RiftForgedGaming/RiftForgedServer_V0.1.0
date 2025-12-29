#include "pch.h"
#include <iostream>
#include <vector>
#include <iomanip>
#include "include/RiftSnapshot/RiftSnapshot.hpp"
#include "include/RiftShared/Ids.hpp"

namespace {
    int gFails = 0;
    void CHECK(bool condition, const char* msg) {
        if (!condition) {
            std::cerr << "[FAIL] " << msg << "\n";
            gFails++;
        }
        else {
            std::cout << "[PASS] " << msg << "\n";
        }
    }

    // Helper to print hash for visual verification
    void PrintHash(const std::vector<uint8_t>& hash) {
        std::cout << "  Hash: ";
        for (auto b : hash) std::cout << std::hex << std::setw(2) << std::setfill('0') << (int)b;
        std::cout << std::dec << "\n";
    }
}

int main() {
    std::cout << "== RiftSnapshot Deterministic Hashing Test ==\n";

    // 1. Setup Test Data
    uint64_t testTick = 12345;
    RF::EntityID eid{ 101 };

    RF::EntitySnapshot entity;
    entity.id = eid;
    entity.position = { 10.0f, 20.0f, 30.0f };
    entity.velocity = { 1.0f, 0.0f, 0.0f };
    entity.health = 100.0f;
    entity.statusEffects = { "Burn", "Slow" };

    // 2. Test: Determinism (Same input -> Same Hash)
    RiftSnapshot::Snapshot snapA(testTick);
    snapA.gatherN1Snapshot({ entity });
    auto hashA = snapA.getSnapshotHash();

    RiftSnapshot::Snapshot snapB(testTick);
    snapB.gatherN1Snapshot({ entity });
    auto hashB = snapB.getSnapshotHash();

    CHECK(hashA == hashB, "Hash determinism check (SnapA == SnapB)");
    PrintHash(hashA);

    // 3. Test: Sensitivity (Change health by 0.1)
    std::cout << "[Test] Modifying data to check hash sensitivity...\n";
    entity.health = 99.9f;
    RiftSnapshot::Snapshot snapC(testTick);
    snapC.gatherN1Snapshot({ entity });
    auto hashC = snapC.getSnapshotHash();

    CHECK(hashA != hashC, "Hash sensitivity check (Health change detected)");
    PrintHash(hashC);

    // 4. Test: Tick Sensitivity
    RiftSnapshot::Snapshot snapD(testTick + 1);
    snapD.gatherN1Snapshot({ entity });
    auto hashD = snapD.getSnapshotHash();

    CHECK(hashC != hashD, "Hash sensitivity check (Tick change detected)");

    // 5. Final Pass/Fail
    if (gFails == 0) {
        std::cout << "\nALL RIFTSNAPSHOT TESTS PASSED\n";
        return 0;
    }
    else {
        std::cout << "\nTEST FAILURES: " << gFails << "\n";
        return 1;
    }
}