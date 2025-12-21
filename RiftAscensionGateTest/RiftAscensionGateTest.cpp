// File: RiftAscensionGateTest.cpp

#include <iostream>
#include <cassert>
#include "include/RiftAscensionGate/AscensionGate.hpp"
#include "include/RiftShared/Ascension/AscensionSave.hpp"
#include "include/RiftShared/Ascension/ProgressionSave.hpp"

namespace RF::AscensionGate {

    // Mock or test data for AscensionSave and ProgressionSave
    RF::AscensionSave createMockAscensionSave() {
        RF::AscensionSave save;
        save.resonanceAvailable = 100;  // Set some initial available resonance points
        save.resonanceSpent = 0;
        save.resonanceLevel = 1;
        save.nodeRanks = { 0, 0, 0 };  // Assume 3 nodes, none unlocked yet
        return save;
    }

    RF::RiftProgressionSave createMockProgressionSave() {
        RF::RiftProgressionSave save;
        save.coreClassLevel = 1;  // Starting class level
        return save;
    }

    void testSpendResonancePoints() {
        RF::AscensionSave ascensionSave = createMockAscensionSave();
        RF::RiftProgressionSave progSave = createMockProgressionSave();
        AscensionGate ascensionGate(ascensionSave, progSave);

        // Test spending resonance points
        SpendResult result = ascensionGate.spendResonancePoints(50);
        assert(result.ok == true);  // Should succeed
        assert(ascensionSave.resonanceAvailable == 50);  // 100 - 50 = 50 available points
        assert(ascensionSave.resonanceSpent == 50);     // 50 spent points
    }

    void testUnlockNode() {
        RF::AscensionSave ascensionSave = createMockAscensionSave();
        RF::RiftProgressionSave progSave = createMockProgressionSave();
        AscensionGate ascensionGate(ascensionSave, progSave);

        // Mock a node that costs 50 points to unlock and is available
        Node node;
        node.id = "node_1";
        node.rp_cost = 50;
        node.slot = 0;  // Mock slot
        node.prereq_ids.push_back("node_0");

        // Test unlocking the node
        bool success = ascensionGate.unlockNode(node.id);
        assert(success == true);  // Should succeed, as we have enough points

        // Check updated resonance values
        assert(ascensionSave.resonanceAvailable == 50);  // 100 - 50 = 50 available points
        assert(ascensionSave.resonanceSpent == 50);     // 50 spent points
    }

    void testProfileBuilding() {
        RF::AscensionSave ascensionSave = createMockAscensionSave();
        RF::RiftProgressionSave progSave = createMockProgressionSave();
        AscensionGate ascensionGate(ascensionSave, progSave);

        // Build profile
        Profile profile = ascensionGate.buildProfile();

        // Verify profile data
        assert(profile.resonanceLevel == ascensionSave.resonanceLevel);
        assert(profile.classLevel == progSave.coreClassLevel);
    }

} // namespace RF::AscensionGate

int main() {
    std::cout << "Running tests...\n";

    // Run all tests
    RF::AscensionGate::testSpendResonancePoints();
    RF::AscensionGate::testUnlockNode();
    RF::AscensionGate::testProfileBuilding();

    std::cout << "All tests passed!\n";
    return 0;
}
