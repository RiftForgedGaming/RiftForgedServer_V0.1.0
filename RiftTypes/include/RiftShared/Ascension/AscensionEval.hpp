#pragma once
#include "include/RiftShared/Ascension/AscensionSave.hpp"
#include "include/RiftShared/Ascension/AscensionTypes.hpp"
#include "include/RiftShared/Ascension/ProgressionSave.hpp"

namespace RF::Ascension {

    // The Global Aggregator
    // Takes the raw save and a collection of all known tree definitions.
    // Returns a single Profile containing the sum of all multiclass powers.
    Profile EvaluateFullCharacter(
        const RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        const std::vector<AscensionTreeDef>& allTrees
    );

} // namespace RF::Ascension