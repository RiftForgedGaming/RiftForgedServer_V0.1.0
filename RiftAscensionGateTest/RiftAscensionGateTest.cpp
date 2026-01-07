#include <iostream>
#include <vector>
#include <string>
#include <memory>
#include <cassert>
#include <iomanip>
#include <array>
#include <functional>

#include "include/RiftAscensionGate/AscensionGate.hpp"
#include "include/RiftShared/Ascension/AscensionSave.hpp"
#include "include/RiftShared/Ascension/ProgressionSave.hpp"
#include "include/RiftAscension/AscensionTree.hpp"
#include "include/RiftShared/Ascension/AscensionTypes.hpp"
#include "include/RiftShared/Ascension/AscensionEval.hpp"

namespace RF::AscensionGate::Test {

    // Helper uses reference to avoid stack copies of TreeDef
    void spendPointsInTree(AscensionGate& gate, const RF::Ascension::AscensionTreeDef& tree, int target, const std::string& label) {
        int spent = 0;
        for (uint16_t i = 0; i < RF::kMaxNodesPerTree && spent < target; ++i) {
            if (tree.hasNode[i]) {
                auto res = gate.tryInvestSlot(i);
                if (res.ok) {
                    spent++;
                }
            }
        }
        std::cout << "  [ACTION] Allocated " << spent << "/" << target << " points in " << label << " Tree." << std::endl;
        assert(spent == target && "Failed to reach deterministic point target.");
    }

    void runLevel60CrossClassTest() {
        std::string baseDir = "./data/ascension";
        auto paths = RF::Ascension::MakeAscensionTreePaths(baseDir);

        // Orchestrator on heap
        auto orchestrator = std::make_unique<RF::Ascension::AscensionCache>(paths);

        // Global Save on heap
        auto globalSave = std::make_unique<RF::AscensionSave>();
        globalSave->resonanceAvailable = 500;
        globalSave->resonanceSpent = 0;
        globalSave->nodeRanks.fill(0);

        // Progression data (Small enough for stack)
        RF::RiftProgressionSave prog;
        prog.coreClassLevel = 60;

        std::cout << ">>> STARTING LEVEL 60 CROSS-CLASS TEST (HEAP ALLOCATED) <<<" << std::endl;

        // 1. Reference trees directly from the cache (No copies)
        const auto& solarTree = orchestrator->GetTree(RF::Ascension::ClassId::Solar);
        const auto& verdantTree = orchestrator->GetTree(RF::Ascension::ClassId::Verdant);
        const auto& glacialTree = orchestrator->GetTree(RF::Ascension::ClassId::Glacial);
        const auto& riftTree = orchestrator->GetTree(RF::Ascension::ClassId::Rift);

        // 2. Initialize Gates on the Heap
        auto solarGate = std::make_unique<AscensionGate>(*globalSave, prog, solarTree);
        auto verdantGate = std::make_unique<AscensionGate>(*globalSave, prog, verdantTree);
        auto glacialGate = std::make_unique<AscensionGate>(*globalSave, prog, glacialTree);
        auto riftGate = std::make_unique<AscensionGate>(*globalSave, prog, riftTree);

        // 3. Deterministic Allocation
        spendPointsInTree(*solarGate, solarTree, 15, "Solar");
        spendPointsInTree(*verdantGate, verdantTree, 15, "Verdant");
        spendPointsInTree(*glacialGate, glacialTree, 15, "Glacial");
        spendPointsInTree(*riftGate, riftTree, 15, "Rift");

        std::cout << "  -> Total Points Spent: " << (int)globalSave->resonanceSpent << std::endl;
        assert(globalSave->resonanceSpent == 60);

        // 4. Evaluation 
        // CRITICAL: We avoid {solarTree, ...} because that calls the copy constructor 4 times on the stack.
        // We push references into a vector. If EvaluateFullCharacter requires objects, we pass a heap-allocated vector.
        std::vector<RF::Ascension::AscensionTreeDef> activeTrees;
        activeTrees.reserve(4);
        activeTrees.push_back(solarTree);   // Copying once into heap-allocated vector storage
        activeTrees.push_back(verdantTree);
        activeTrees.push_back(glacialTree);
        activeTrees.push_back(riftTree);

        auto profile = RF::Ascension::EvaluateFullCharacter(*globalSave, prog, activeTrees);

        // 5. Output Verification
        std::cout << "\n>>> FINAL CROSS-CLASS PROFILE DUMP <<<" << std::endl;
        std::cout << std::fixed << std::setprecision(3);
        std::cout << "  Class Damage Scalar: " << profile.classScalarMul << "x" << std::endl;
        std::cout << "  Crit Chance Bonus:    " << profile.classCritChanceBonus << std::endl;
        std::cout << "  AOE Radius Mul:       " << profile.aoeRadiusMul << "x" << std::endl;
        std::cout << "  Abilities Unlocked:   " << profile.unlockedAbilities.size() << std::endl;

        if (!profile.perAbility.empty()) {
            std::cout << "\n  [MASTERY] Cross-Class Ability Mods:" << std::endl;
            for (const auto& entry : profile.perAbility) {
                std::cout << "    - Ability " << entry.abilityId << ": " << entry.mods.scalarMul << "x Dmg" << std::endl;
            }
        }

        std::cout << "\n  [PASS] Deterministic 60-point cross-class distribution verified." << std::endl;
    }
}

int main() {
    try {
        RF::AscensionGate::Test::runLevel60CrossClassTest();
        return 0;
    }
    catch (const std::exception& e) {
        std::cerr << "\n[FATAL] " << e.what() << std::endl;
        return 1;
    }
}