// File: inclide/RiftGameSim/Events.hpp
#pragma once
#include <cstdint>
#include <variant>
#include "include/RiftShared/Ids.hpp"

namespace RF::GameSim {

    enum class DenyReason : std::uint8_t {
        Unknown = 0,
        InvalidCaster,
        NoSuchAbility,
        NoVariantForWeapon,
        OnCooldown,
        InsufficientWill,
        BlockedByStatus,
        WorldQueryUnavailable,
        RuntimeFailed
    };

    struct AbilityDeniedEvent {
        EntityID caster{};
        AbilityID ability{ 0 };
        DenyReason reason{ DenyReason::Unknown };
        float cooldown_remaining_s{ 0.0f };
        float will_missing{ 0.0f };
    };

    struct AbilityAcceptedEvent {
        EntityID caster{};
        AbilityID ability{ 0 };
    };

    using Event = std::variant<AbilityDeniedEvent, AbilityAcceptedEvent>;
}
