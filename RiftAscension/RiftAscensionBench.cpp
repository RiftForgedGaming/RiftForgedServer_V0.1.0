// main.cpp — benchmark: first-pick-any-class + multiclass unlock at RL10
// Build: link against RiftAscension.lib (AscensionService + InMemoryDataSource)

#include "pch.h"
#include <iostream>
#include <memory>
#include <string>
#include "include/RiftAscension/AscensionService.hpp"
#include "include/RiftAscension/PlayerState.hpp"
#include "include/RiftAscension/ViewModel.hpp"
#include "include/RiftAscension/AscensionEnums.hpp"
#include "include/RiftAscension/AscensionIds.hpp"

// Factory provided by your InMemoryDataSource
extern "C" RF::Ascension::IDataSource* RF_CreateInMemoryAscensionDS();

using namespace RF::Ascension;

static void PrintTree(const TreeVM& tree, const char* title)
{
    std::cout << "== " << title << " ==\n";
    std::cout << "Resonance: available=" << tree.resonanceAvailable
        << " spent=" << tree.resonanceSpent << "\n\n";

    for (const auto& br : tree.branches) {
        std::cout << "[Branch] " << br.name << (br.unlocked ? "" : " (locked)") << "\n";
        for (const auto& cl : br.clusters) {
            std::cout << "  - Cluster: " << cl.title << "\n";
            for (const auto& n : cl.nodes) {
                std::cout << "      Node #" << n.id.v << " \"" << n.name << "\"  Rank "
                    << n.rank << "/" << n.maxRank
                    << "  canIncrease=" << (n.canIncrease ? "yes" : "no");
                if (n.canIncrease) std::cout << "  nextCostRP=" << n.nextCostRP;
                std::cout << "\n";
                if (!n.reqs.empty()) {
                    std::cout << "        Requirements for next rank:\n";
                    for (const auto& r : n.reqs) {
                        std::cout << "          - [" << (r.met ? "OK" : "NO") << "] " << r.text << "\n";
                    }
                }
            }
        }
        for (const auto& n : br.sideNodes) {
            std::cout << "  - Side Node #" << n.id.v << " \"" << n.name << "\" Rank "
                << n.rank << "/" << n.maxRank
                << " canIncrease=" << (n.canIncrease ? "yes" : "no") << "\n";
        }
        std::cout << "\n";
    }
}

static void PrintNodeResult(const char* label, const RankResult& rr)
{
    std::cout << "\n-- " << label << " --\n";
    if (!rr.ok) {
        std::cout << "IncreaseRank FAILED: " << rr.reason << "\n";
        return;
    }
    std::cout << "IncreaseRank OK. Resonance now: available=" << rr.resonanceAvailable
        << " spent=" << rr.resonanceSpent << "\n";
    const auto& n = rr.updatedNode;
    std::cout << "Node #" << n.id.v << " \"" << n.name << "\"  Rank "
        << n.rank << "/" << n.maxRank
        << "  canIncrease=" << (n.canIncrease ? "yes" : "no");
    if (n.canIncrease) std::cout << "  nextCostRP=" << n.nextCostRP;
    std::cout << "\n";
}

static const char* ClassName(ClassId c)
{
    switch (c) {
    case ClassId::Solar:   return "Solar";
    case ClassId::Frost:   return "Frost";
    case ClassId::Verdant: return "Verdant";
    case ClassId::Rift:    return "Rift";
    default:               return "None";
    }
}
#include <cstdio>
#include <exception>

static void TermHook() {
    std::fputs("std::terminate() called\n", stdout);
    std::fflush(stdout);
    std::abort();
}

int main() {
    std::set_terminate(TermHook);
    std::puts("riftascension: starting (before DS)");
    std::fflush(stdout);

    try {
        std::unique_ptr<IDataSource> ds(RF_CreateInMemoryAscensionDS());
        std::puts("DS constructed");
        std::fflush(stdout);

        AscensionService svc(*ds);
        std::puts("Service constructed");
        std::fflush(stdout);


    // Player starts with no primary class, below RL10
    PlayerState ps{};
    ps.resonanceAvailable = 10;
    ps.resonanceSpent = 0;
    ps.resonanceLevel = 1;              // gate is active (<10)
    ps.primaryClass = ClassId::None;  // no pick yet

    // Give class levels so node reqs pass regardless of branch (we're testing gating & picking)
    ps.classLevel[(int)ClassId::Solar] = 10;
    ps.classLevel[(int)ClassId::Frost] = 10;
    ps.classLevel[(int)ClassId::Verdant] = 10;
    ps.classLevel[(int)ClassId::Rift] = 10;

    // Convenience access rules for filtered UI
    auto MakeAR = [&]() {
        AccessRules ar{};
        ar.resonanceLevel = ps.resonanceLevel;
        ar.primaryClass = ps.primaryClass;
        ar.unlockAllAtRL10 = true;
        return ar;
        };

    // IDs expected by the DS
    const NodeId solar{ 1000 };
    const NodeId frost{ 2000 };
    const NodeId verdant{ 3000 };
    const NodeId rift{ 4000 };

    // Initial view — pre-pick: filtered VM should show all core branches so player can choose
    {
        auto vm = svc.BuildTreeVM_Filtered(ps, MakeAR());
        PrintTree(vm, "Initial (Pre-pick, RL<10) — All cores visible, none chosen");
        std::cout << "PrimaryClass=" << ClassName(ps.primaryClass) << "  RL=" << ps.resonanceLevel << "\n";
    }

    // First purchase: choose a non-Solar start (Rift) — should lock primaryClass=Rift
    {
        auto rr = svc.IncreaseRank(ps, rift);
        PrintNodeResult("Pick RIFT first (expect OK + primaryClass=Rift)", rr);
        std::cout << "PrimaryClass is now: " << ClassName(ps.primaryClass) << "\n";

        auto vm = svc.BuildTreeVM_Filtered(ps, MakeAR());
        PrintTree(vm, "After picking RIFT (RL<10) — Only RIFT branch spendable/visible");
    }

    // Try to spend in another class before RL10 — should FAIL "Locked until Resonance 10"
    {
        auto rr = svc.IncreaseRank(ps, solar);
        PrintNodeResult("Try SOLAR before RL10 (expect FAIL: locked)", rr);
    }

    // Raise RL to 10 — multiclass unlocks; now we can spend in Solar, Frost, Verdant too
    ps.resonanceLevel = 10;

    {
        auto vm = svc.BuildTreeVM_Filtered(ps, MakeAR());
        PrintTree(vm, "RL=10 — All core branches unlocked");
        std::cout << "PrimaryClass remains: " << ClassName(ps.primaryClass) << " (spending allowed in any)\n";
    }

    // Spend in Solar now — should succeed at RL10
    {
        auto rr = svc.IncreaseRank(ps, solar);
        PrintNodeResult("Spend in SOLAR at RL=10 (expect OK)", rr);
    }

    // (Optional) show quick attempts in the remaining two cores
    {
        auto rrF = svc.IncreaseRank(ps, frost);
        PrintNodeResult("Spend in FROST at RL=10 (expect OK)", rrF);

        auto rrV = svc.IncreaseRank(ps, verdant);
        PrintNodeResult("Spend in VERDANT at RL=10 (expect OK)", rrV);
    }

    // Final snapshot
    {
        auto vmAll = svc.BuildTreeVM(ps); // unfiltered dump
        PrintTree(vmAll, "Final (unfiltered)");
        std::cout << "PrimaryClass=" << ClassName(ps.primaryClass)
            << "  RL=" << ps.resonanceLevel
            << "  Resonance available=" << ps.resonanceAvailable
            << " spent=" << ps.resonanceSpent << "\n";
    }
    }
    catch (const std::exception& e) {
        std::printf("EXCEPTION: %s\n", e.what());
        std::fflush(stdout);
        return 2;
    }
    catch (...) {
        std::puts("EXCEPTION: unknown");
        std::fflush(stdout);
        return 3;
    }
    std::cout << "\nBenchmark complete.\n";
    return 0;
}