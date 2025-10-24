#pragma once
#include <vector>
#include <optional>
#include "AscensionTypes.hpp"

namespace RF::Ascension {
    struct IDataSource {
        virtual ~IDataSource() = default;
        virtual const std::vector<BranchDef>& branches() const = 0;
        virtual const std::vector<ClusterDef>& clusters() const = 0;
        virtual const std::vector<NodeDef>& nodes() const = 0;

        virtual std::optional<const BranchDef*> findBranch(BranchId) const = 0;
        virtual std::optional<const ClusterDef*> findCluster(ClusterId) const = 0;
        virtual std::optional<const NodeDef*> findNode(NodeId) const = 0;
    };
}
