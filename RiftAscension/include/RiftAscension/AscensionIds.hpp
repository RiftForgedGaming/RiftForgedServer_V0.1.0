// File:: AscensionIds.hpp
#pragma once
#include <cstdint>
#include <functional>

namespace RF::Ascension {
    template<typename Tag> struct IdT {
        uint32_t v{ 0 };
        constexpr bool operator==(const IdT& o) const noexcept { return v == o.v; }
        constexpr bool operator!=(const IdT& o) const noexcept { return v != o.v; }
        constexpr explicit operator bool() const noexcept { return v != 0; }
    };

    struct BranchTag {};
    struct ClusterTag {};
    struct NodeTag {};
    struct AbilityTag {};
    using BranchId = IdT<BranchTag>;
    using ClusterId = IdT<ClusterTag>;
    using NodeId = IdT<NodeTag>;
    using AbilityId = IdT<AbilityTag>;
}

namespace std {
    template<> struct hash<RF::Ascension::NodeId> {
        size_t operator()(const RF::Ascension::NodeId& x) const noexcept { return x.v; }
    };
    template<> struct hash<RF::Ascension::ClusterId> {
        size_t operator()(const RF::Ascension::ClusterId& x) const noexcept { return x.v; }
    };
    template<> struct hash<RF::Ascension::BranchId> {
        size_t operator()(const RF::Ascension::BranchId& x) const noexcept { return x.v; }
    };
}
