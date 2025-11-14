#pragma once
#include <cstdint>

namespace RF::Ascension {
    enum class NodeKind : uint8_t { Ability, Modifier, SurgeSlot, Utility, Sink };
    enum class ReqKind : uint8_t {
        ClassLevelAtLeast, SpecLevelAtLeast, HasNode,
        StoryFlag, ResonancePointsAtLeast, InBranchDepthAtLeast
    };
    enum class CostKind : uint8_t { ResonancePoint, Gold, Shimmer };
    enum class EffectKind : uint8_t {
        UnlockAbility, ModifyParam, AddPassiveStat,
        AddTag, SurgeUpgrade
    };

    enum class ClassId : uint8_t { Solar, Frost, Verdant, Rift, None = 255 };
    enum class SpecId : uint8_t { Threnody, Tenebris, Celestia, Chimera, None = 255 };
}
