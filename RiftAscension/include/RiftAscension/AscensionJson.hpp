#pragma once

#include <string>
#include "include/RiftShared/Ascension/AscensionTypes.hpp"

namespace RF::Ascension {

    // Throws std::runtime_error on any parse/validation failure.
    AscensionTreeDef LoadTreeFromFile(const std::string& path);

} // namespace RF::Ascension
