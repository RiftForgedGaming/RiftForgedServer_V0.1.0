#pragma once
#include <cstdint>
#include "AscensionTypes.hpp"   // AscensionTreeDef, ClassId

namespace RF::Ascension {

    struct IDataSource {
        virtual ~IDataSource() = default;
        virtual const AscensionTreeDef& GetTree(ClassId cls) const = 0;
    };

    // Implemented in AscensionTrees.cpp
    const IDataSource& GetJsonClassTrees();

} // namespace RF::Ascension
