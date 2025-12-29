// RiftAscensionBench.cpp
#include "pch.h"

#include "include/RiftAscension/AscensionTree.hpp"
#include "include/RiftAscension/AscensionJson.hpp"

// New evaluator API (as previously outlined)
#include "include/RiftAscension/AscensionEval.hpp"
#include "include/RiftShared/Ascension/AscensionEvalTypes.hpp"

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <bit>
#include <algorithm>

namespace {

    using Clock = std::chrono::high_resolution_clock;

    static uint64_t NowUs()
    {
        const auto t = Clock::now().time_since_epoch();
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(t).count();
    }

    static const char* ClassName(RF::Ascension::ClassId c)
    {
        using RF::Ascension::ClassId;
        switch (c)
        {
        case ClassId::Solar:   return "Solar";
        case ClassId::Glacial: return "Glacial";
        case ClassId::Verdant: return "Verdant";
        case ClassId::Rift:    return "Rift";
        default:               return "None";
        }
    }

    static int CountNodesPresent(const RF::Ascension::AscensionTreeDef& t)
    {
        int n = 0;
        for (uint16_t s = 0; s < RF::Ascension::kMaxNodesPerTree; ++s)
            if (t.hasNode[s]) ++n;
        return n;
    }

    static int CountOwned(const RF::Ascension::AscensionSpendState& st)
    {
        return (int)st.owned.count();
    }

    static uint64_t Mix64(uint64_t h, uint64_t v)
    {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    static uint64_t HashF32(float f)
    {
        const uint32_t u = std::bit_cast<uint32_t>(f);
        return (uint64_t)u;
    }

    static uint64_t HashAgg(const RF::Ascension::AscensionAggregates& a)
    {
        uint64_t h = 0xcbf29ce484222325ull;

        h = Mix64(h, HashF32(a.classScalarMul));
        h = Mix64(h, HashF32(a.classCritChanceBonus));
        h = Mix64(h, HashF32(a.willRegenMul));

        h = Mix64(h, HashF32(a.aoeRadiusMul));
        h = Mix64(h, HashF32(a.aoeScalarMul));
        h = Mix64(h, HashF32(a.kineticAoeRadiusMul));
        h = Mix64(h, HashF32(a.spellAoeRadiusMul));

        h = Mix64(h, HashF32(a.dotDurationMul));
        h = Mix64(h, HashF32(a.dotScalarMul));

        h = Mix64(h, HashF32(a.searingDurationMul));
        h = Mix64(h, (uint64_t)(uint32_t)a.extraSearingStacksOnCrit);

        h = Mix64(h, HashF32(a.overloadedDurationMul));
        h = Mix64(h, HashF32(a.overloadedApplyChanceBonus));

        h = Mix64(h, HashF32(a.shockPenetrationBonus));
        h = Mix64(h, HashF32(a.radiantPenetrationBonus));
        h = Mix64(h, HashF32(a.penetrationBonusAdd));
        h = Mix64(h, HashF32(a.radiantCritChanceBonus));

        h = Mix64(h, HashF32(a.kineticAttackSpeedMul));
        h = Mix64(h, HashF32(a.castSpeedMul));

        h = Mix64(h, HashF32(a.buffDurationMul));
        h = Mix64(h, HashF32(a.buffDamageMulBonus));

        h = Mix64(h, HashF32(a.nukeScalarMul));
        h = Mix64(h, HashF32(a.nukeCritChanceBonus));

        h = Mix64(h, HashF32(a.chainRangeMul));
        h = Mix64(h, HashF32(a.chainScalarMul));

        h = Mix64(h, HashF32(a.locusRadiusMul));
        h = Mix64(h, HashF32(a.locusPulseScalarMul));

        h = Mix64(h, HashF32(a.forkScalarOfPrimaryMul));
        h = Mix64(h, (uint64_t)(a.hasCornerstone ? 1 : 0));

        h = Mix64(h, (uint64_t)a.unlockedAbilities.size());
        h = Mix64(h, (uint64_t)a.abilityMasteries.size());
        h = Mix64(h, (uint64_t)a.cooldownMods.size());

        return h;
    }

    static RF::Ascension::AscensionSpendState BuildFullSpend_BySlot(const RF::Ascension::AscensionTreeDef& t, int classLevel)
    {
        RF::Ascension::AscensionSpendState st{};
        st.classLevel = classLevel;
        st.spentRp = 0;

        for (uint16_t s = 0; s < RF::Ascension::kMaxNodesPerTree; ++s)
        {
            if (!t.hasNode[s]) continue;

            RF::Ascension::PurchaseCheck chk{};
            (void)RF::Ascension::Purchase(t, st, (RF::Ascension::NodeSlot)s, &chk);
        }

        return st;
    }

    static void PrintTreeSummary(const RF::Ascension::AscensionTreeDef& t)
    {
        std::printf("  schema = %s\n", t.schema.c_str());
        std::printf("  max_rp = %d\n", t.maxResonancePoints);
        std::printf("  nodes  = %d / %u\n", CountNodesPresent(t), (unsigned)RF::Ascension::kMaxNodesPerTree);
    }

} // namespace

int main(int argc, char** argv)
{
    std::string baseDir = ".\\data\\ascension\\";
    if (argc >= 2 && argv[1] && argv[1][0])
        baseDir = argv[1];

    std::printf("[RiftAscensionBench]\n");
    std::printf("  baseDir = %s\n", baseDir.c_str());

    const uint64_t t0 = NowUs();
    RF::Ascension::AscensionTree tree(RF::Ascension::MakeAscensionTreePaths(baseDir));
    const uint64_t t1 = NowUs();
    std::printf("  ctor/load_us = %llu\n\n", (unsigned long long)(t1 - t0));

    const RF::Ascension::ClassId classes[] = {
        RF::Ascension::ClassId::Solar,
        RF::Ascension::ClassId::Glacial,
        RF::Ascension::ClassId::Verdant,
        RF::Ascension::ClassId::Rift
    };

    for (auto c : classes)
    {
        const auto& def = tree.GetTree(c);
        std::printf("[class %s]\n", ClassName(c));
        PrintTreeSummary(def);

        const auto st = BuildFullSpend_BySlot(def, 20);
        const auto agg = RF::Ascension::Evaluate(def, st);

        std::printf("  spend: owned=%d spent_rp=%d\n", CountOwned(st), st.spentRp);
        std::printf("  eval : unlocks=%u masteries=%u cdrmods=%u cornerstone=%s\n",
            (unsigned)agg.unlockedAbilities.size(),
            (unsigned)agg.abilityMasteries.size(),
            (unsigned)agg.cooldownMods.size(),
            agg.hasCornerstone ? "true" : "false");

        const uint64_t h = HashAgg(agg);
        std::printf("  eval_hash64 = 0x%llx\n\n", (unsigned long long)h);
    }

    // Bench: Evaluate() on a fully-owned build for each class.
    {
        const int iters = 20000000;
        uint64_t sink = 100;

        const uint64_t b0 = NowUs();
        for (int i = 0; i < iters; ++i)
        {
            for (auto c : classes)
            {
                const auto& def = tree.GetTree(c);
                const auto st = BuildFullSpend_BySlot(def, 20);
                const auto agg = RF::Ascension::Evaluate(def, st);
                sink ^= HashAgg(agg);
            }
        }
        const uint64_t b1 = NowUs();

        std::printf("[bench Evaluate]\n");
        std::printf("  iters = %d (4 evals per iter)\n", iters);
        std::printf("  time_us = %llu\n", (unsigned long long)(b1 - b0));
        std::printf("  sink = %llu\n\n", (unsigned long long)sink);
    }

    // Bench: BuildUiState() (what your client planner will need later).
    {
        const int iters = 200000;
        uint64_t sink = 0;

        const uint64_t b0 = NowUs();
        for (int i = 0; i < iters; ++i)
        {
            for (auto c : classes)
            {
                const auto& def = tree.GetTree(c);
                const auto st = BuildFullSpend_BySlot(def, 20);
                const auto ui = RF::Ascension::BuildUiState(def, st);

                sink ^= (uint64_t)ui[0].owned;
                sink ^= (uint64_t)ui[0].canBuy << 1;
                sink ^= (uint64_t)ui[0].blockedBy << 8;
            }
        }
        const uint64_t b1 = NowUs();

        std::printf("[bench BuildUiState]\n");
        std::printf("  iters = %d (4 ui builds per iter)\n", iters);
        std::printf("  time_us = %llu\n", (unsigned long long)(b1 - b0));
        std::printf("  sink = %llu\n\n", (unsigned long long)sink);
    }

    // Bench: CanPurchase() scan over all slots (good for hot UI “hover” logic).
    {
        const int iters = 400000;
        uint64_t sink = 0;

        const uint64_t b0 = NowUs();
        for (int i = 0; i < iters; ++i)
        {
            for (auto c : classes)
            {
                const auto& def = tree.GetTree(c);
                RF::Ascension::AscensionSpendState st{};
                st.classLevel = 20;

                for (uint16_t s = 0; s < RF::Ascension::kMaxNodesPerTree; ++s)
                {
                    const auto chk = RF::Ascension::CanPurchase(def, st, (RF::Ascension::NodeSlot)s);
                    sink ^= (uint64_t)chk.fail;
                    sink ^= (uint64_t)chk.requiredRp << 8;
                }
            }
        }
        const uint64_t b1 = NowUs();

        std::printf("[bench CanPurchaseScan]\n");
        std::printf("  iters = %d (4 scans per iter)\n", iters);
        std::printf("  time_us = %llu\n", (unsigned long long)(b1 - b0));
        std::printf("  sink = %llu\n\n", (unsigned long long)sink);
    }

    std::printf("[RESULT] OK\n");
    return 0;
}
