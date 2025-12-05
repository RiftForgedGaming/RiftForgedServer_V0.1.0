// BasicAttack.hpp — legacy tag for data-driven Basic Attack
#pragma once

namespace RiftAbilities::Player::Combat::BasicAttack {

    // Intentionally no ExecuteContext / Execute here.
    // Basic Attack is defined in the JSON ability packs and executed by RiftCombat.
    //
    // Keep this namespace so old includes keep compiling; delete it once
    // all call sites are migrated to pure data-driven lookup (AbilityID / id_path).
}
