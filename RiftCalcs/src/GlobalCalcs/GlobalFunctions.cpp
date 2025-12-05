// File: src/GlobalCalcs/GlobalFunctions.cpp
#include "pch.h"
#include "../../include/GlobalCalcs/GlobalFunctions.hpp"

#include <algorithm>
#include <cstdint>

#include "include/RiftShared/Entity.hpp"  // StatsComponent, Progression

namespace RF {

    bool apply_damage(StatsComponent& stats, int32_t damage) {
        if (damage <= 0) {
            return false; // no-op, nobody died
        }

        const int64_t cur = static_cast<int64_t>(stats.health);
        int64_t nxt = cur - static_cast<int64_t>(damage);
        if (nxt < 0) nxt = 0;

        stats.health = static_cast<int32_t>(nxt);

        const bool died = (stats.health <= 0);
        stats.isAlive = !died;
        return died;
    }

    bool spend_will(StatsComponent& stats, int32_t amount) {
        if (amount <= 0) {
            return true; // treat non-positive spend as success/no-op
        }

        if (stats.will < amount) {
            return false; // not enough Will
        }

        stats.will -= amount;
        return true;
    }

    bool heal(StatsComponent& stats, int32_t amount) {
        if (amount <= 0) {
            return false; // no change
        }

        const int64_t cur = static_cast<int64_t>(stats.health);
        int64_t nxt = cur + static_cast<int64_t>(amount);

        const int64_t maxH = static_cast<int64_t>(stats.maxHealth);
        if (nxt > maxH) nxt = maxH;
        if (nxt < 0)     nxt = 0;

        const int32_t before = stats.health;
        stats.health = static_cast<int32_t>(nxt);

        // If you ever want "heal can resurrect", keep isAlive in sync here:
        stats.isAlive = (stats.health > 0);

        return stats.health != before;
    }

    bool add_will(StatsComponent& stats, int32_t amount) {
        if (amount == 0) {
            return false; // no change
        }

        int64_t cur = static_cast<int64_t>(stats.will);
        int64_t nxt = cur + static_cast<int64_t>(amount);

        if (nxt < 0) nxt = 0;
        const int64_t maxW = static_cast<int64_t>(stats.maxWill);
        if (nxt > maxW) nxt = maxW;

        const int32_t before = stats.will;
        stats.will = static_cast<int32_t>(nxt);
        return stats.will != before;
    }

    bool apply_class_xp(Progression& pr, uint32_t amount) {
        if (amount == 0) {
            return false;
        }

        pr.classXP += amount;
        bool leveled = false;

        while (pr.classXP >= Progression::ClassNeed(
            static_cast<uint16_t>(pr.classLevel + 1))) {
            pr.classXP -= Progression::ClassNeed(
                static_cast<uint16_t>(pr.classLevel + 1));
            ++pr.classLevel;
            leveled = true;
        }

        return leveled;
    }

    bool apply_resonance_xp(Progression& pr, uint32_t amount) {
        if (amount == 0) {
            return false;
        }

        pr.resonanceXP += amount;
        bool leveled = false;

        while (pr.resonanceXP >= Progression::ResonanceNeed(
            static_cast<uint16_t>(pr.resonanceLevel + 1))) {
            pr.resonanceXP -= Progression::ResonanceNeed(
                static_cast<uint16_t>(pr.resonanceLevel + 1));
            ++pr.resonanceLevel;
            leveled = true;
        }

        return leveled;
    }

    bool is_alive(const StatsComponent& stats) {
        return stats.health > 0;
    }
}
