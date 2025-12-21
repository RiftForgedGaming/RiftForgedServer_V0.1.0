// RiftAscension/include/RiftAscension/AscensionEnums.hpp (Again could go in RiftTypes/include/RiftShared/Ascenion?)
#pragma once
#include <cstdint>

namespace RF::Ascension {

    enum class NodeKind : uint8_t {
        Start = 0,      // "start"
        Minor,          // "minor"
        Major,          // "major"
        Mastery,        // "mastery" – rotational skill mastery
        SurgeMastery,   // "surge_mastery" – Inner Radiance, Rift Overload, etc.
        Capstone,       // "capstone" – Divine Radiance, Galvanic Instability
        // Keep these as optional / future:
        Utility,
        Sink
    };

    enum class ReqKind : uint8_t {
        ClassLevelAtLeast,
        SpecLevelAtLeast,
        HasNode,
        StoryFlag,
        ResonancePointsAtLeast,
        InBranchDepthAtLeast
    };

    enum class CostKind : uint8_t { ResonancePoint, Gold, Shimmer };

    enum class EffectKind : uint8_t {
        UnlockAbility,
        ModifyParam,
        AddPassiveStat,
        AddTag,
        SurgeUpgrade
    };

    enum class ClassId : uint8_t { Solar = 0, Glacial, Verdant, Rift, None = 255 };
    enum class SpecId : uint8_t { Threnody = 0, Tenebris, Celestia, Chimera, None = 255 };

} // namespace RF::Ascension
