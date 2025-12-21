#pragma once

#include "include/RiftShared/Ascension/AscensionTypes.hpp"   // AscensionTreeDef
#include "include/RiftShared/Ascension/AscensionEnums.hpp"   // ClassId

namespace RF::Ascension {

    struct IDataSource {
        virtual ~IDataSource() = default;
        virtual const AscensionTreeDef& GetTree(ClassId cls) const = 0;
    };

} // namespace RF::Ascension
