#pragma once

#include <string>
#include <memory> // Required for unique_ptr
#include "include/RiftShared/Ascension/AscensionTypes.hpp"

namespace RF::Ascension {

    // Throws std::runtime_error on any parse/validation failure.
    // Returns a heap-allocated tree to prevent stack overflow.
    std::unique_ptr<AscensionTreeDef> LoadTreeFromFile(const std::string& path);

} // namespace RF::Ascension