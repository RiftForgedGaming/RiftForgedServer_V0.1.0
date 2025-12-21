#include "pch.h"

#include "../../include/AscensionCalcs/AscensionOps.hpp"

namespace RF::Calcs::Ascension {

    using RF::Ascension::ClassId;
    using RF::Ascension::NodeSlot;
    using RF::Ascension::AscensionTreeDef;
    using RF::Ascension::NodeDef;
    using RF::Ascension::GetJsonClassTrees;

    SpendRpcError SpendNodeOnServer(
        RF::RiftState& state,
        RF::EntityID           id,
        ClassId                cls,
        NodeSlot               nodeSlot,
        SpendResult& outSpend,
        SpendReason& outReason)
    {
        AscensionComponent asc{};
        Progression        prog{};

        if (!state.get_ascension(id, asc))
            return SpendRpcError::InvalidEntity;
        if (!state.get_progression(id, prog))
            return SpendRpcError::InvalidEntity;

        const auto& ds = GetJsonClassTrees();
        const auto& tree = ds.GetTree(cls);

        if (nodeSlot >= RF::Ascension::kMaxNodesPerTree ||
            !tree.hasNode[nodeSlot])
        {
            return SpendRpcError::NodeOutOfRange;
        }

        const NodeDef& node = tree.nodes[nodeSlot];

        if (!CanSpendNode(asc, prog, node, outReason)) {
            return SpendRpcError::CannotSpend;
        }

        if (!SpendNode(asc, prog, node, nodeSlot, outSpend)) {
            // CanSpendNode said yes but SpendNode failed => treat as CannotSpend
            return SpendRpcError::CannotSpend;
        }

        state.set_ascension(id, asc);
        state.set_progression(id, prog);

        return SpendRpcError::Ok;
    }

    bool BuildProfileForEntity(
        RF::RiftState& state,
        RF::EntityID           id,
        ClassId                cls,
        AscensionProfile& outProfile)
    {
        AscensionComponent asc{};
        Progression        prog{};

        if (!state.get_ascension(id, asc))
            return false;
        if (!state.get_progression(id, prog))
            return false;

        outProfile = BuildProfileForClass(asc, prog, cls);
        return true;
    }

} // namespace RF::Calcs::Ascension
