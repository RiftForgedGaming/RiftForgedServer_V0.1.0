// File: include/GlobalCalcs/GlobalFunctions.hpp
#pragma once

#include <cstdint>

namespace RF {

    struct StatsComponent;
    struct Progression;

    // Returns true if the target died (health <= 0) after applying damage.
    bool apply_damage(StatsComponent& stats, int32_t damage);

    // Returns true if Will was successfully spent (or amount <= 0),
    // false if there wasn't enough Will.
    bool spend_will(StatsComponent& stats, int32_t amount);

    // Returns true if health changed (healed by a positive amount),
    // false if amount <= 0 or already at max.
    bool heal(StatsComponent& stats, int32_t amount);

    // Returns true if Will changed, false if amount == 0 or clamped to same value.
    bool add_will(StatsComponent& stats, int32_t amount);

    // Returns true if at least one class level-up occurred.
    bool apply_class_xp(Progression& pr, uint32_t amount);

    // Returns true if at least one resonance level-up occurred.
    bool apply_resonance_xp(Progression& pr, uint32_t amount);

    // Canonical "alive" predicate.
    bool is_alive(const StatsComponent& stats);
}
