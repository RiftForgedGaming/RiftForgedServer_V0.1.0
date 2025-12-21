#pragma once
#include <array>

#include "include/RiftShared/Ascension/AscensionEvalTypes.hpp"

namespace RF::Ascension {

    PurchaseCheck CanPurchase(const AscensionTreeDef& tree,
        const AscensionSpendState& st,
        NodeSlot slot);

    bool Purchase(const AscensionTreeDef& tree,
        AscensionSpendState& st,
        NodeSlot slot,
        PurchaseCheck* outFail = nullptr);

    AscensionAggregates Evaluate(const AscensionTreeDef& tree,
        const AscensionSpendState& st);

    std::array<NodeUiState, kMaxNodesPerTree> BuildUiState(const AscensionTreeDef& tree,
        const AscensionSpendState& st);

} // namespace RF::Ascension
