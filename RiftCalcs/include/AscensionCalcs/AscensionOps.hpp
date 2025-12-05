#pragma once

#include <cstdint>
#include <cstddef>

#include "include/RiftShared/Entity.hpp"           // EntityID, AscensionComponent, Progression
#include "include/RiftState/RiftState.hpp"         // RiftState
#include "include/RiftAscension/AscensionTypes.hpp"
#include "include/RiftAscension/IDataSource.hpp"

#include "AscensionCalcs.hpp"       // SpendResult, SpendReason, AscensionProfile

namespace RF::Calcs::Ascension {

    enum class SpendRpcError : uint8_t {
        Ok = 0,
        InvalidEntity,
        TreeNotFound,
        NodeOutOfRange,
        CannotSpend,
    };

    // Server-authoritative spend for a single node
    SpendRpcError SpendNodeOnServer(
        RF::RiftState& state,
        RF::EntityID               id,
        RF::Ascension::ClassId     cls,
        RF::Ascension::NodeSlot    nodeSlot,
        SpendResult& outSpend,
        SpendReason& outReason
    );

    // Convenience: build profile for an entity + class
    bool BuildProfileForEntity(
        RF::RiftState& state,
        RF::EntityID                       id,
        RF::Ascension::ClassId             cls,
        AscensionProfile& outProfile
    );

} // namespace RF::Calcs::Ascension
