#include "pch.h"
#include "../../include/RiftCombat/RiftCombat.hpp"
#include <algorithm> // std::max, std::min
#include <cmath>     // std::abs, std::lround

namespace RFCombat {

    // -------- utils --------
    inline double System::clampd(double v, double lo, double hi) {
        return std::max(lo, std::min(hi, v));
    }
    inline bool System::nearlyZero(double v) {
        return std::abs(v) <= 1e-8;
    }

    // -------- main tick --------
    void System::tick(Seconds dtS, Combatant* list, size_t count) {
        if (!list || count == 0) return;

        // Precompute integer ms once (deterministic idle timer)
        const uint32_t addMs = (uint32_t)std::lround(dtS * 1000.0);
        const uint32_t exitMs = (uint32_t)std::lround(cfg.exitCombatCooldownS * 1000.0);

        for (size_t i = 0; i < count; ++i) {
            Combatant& c = list[i];

            // GCD
            c.gcdRemaining = std::max(0.0, c.gcdRemaining - dtS);

            // Channel tick
            if (c.channel) tickChannel(c, dtS);

            // Regen (HP/Will)
            tickRegen(c, dtS);

            // Exit combat timer
            if (c.state == CombatState::InCombat) {
                c.timeSinceHostileMs += addMs;
                if (c.timeSinceHostileMs >= exitMs) {
                    c.state = CombatState::OutOfCombat;
                    c.timeSinceHostileMs = 0;
                    if (ev.onExitCombat) ev.onExitCombat(c);
                }
            }
        }
    }

    // -------- gates --------
    void System::onAttackCommand(Combatant& actor, bool viable, bool inSafezone) {
        if (viable && !inSafezone) enterCombat(actor);
        // else ignore; safe-zone or non-viable does not gate combat
    }

    void System::applyDamage(Combatant* attacker, Combatant& defender, double amount) {
        if (attacker) enterCombat(*attacker);
        enterCombat(defender);

        if (defender.health.current <= 0.0) return;
        defender.health.current = clampd(defender.health.current - amount, 0.0, defender.health.max);

        // Damage interrupts channels
        if (defender.channel) {
            interrupt(defender, "damage");
        }
    }

    void System::basicAttackHit(Combatant& attacker, Combatant& defender) {
        enterCombat(attacker);
        enterCombat(defender);

        const double baseGain = cfg.baseOnHitWillFracOfSelfMax * attacker.will.max * attacker.mods.onHitWillBaseMul;
        const double stealCap = cfg.stealOnHitWillFracOfTargetMax * defender.will.max * attacker.mods.onHitWillStealMul;

        const double before = defender.will.current;
        const double steal = std::min(stealCap, defender.will.current);

        defender.will.current = clampd(defender.will.current - steal, 0.0, defender.will.max);
        attacker.will.current = clampd(attacker.will.current + baseGain + steal, 0.0, attacker.will.max);

        // One-time "Will Break" when crossing to 0
        if (before > 0.0 && defender.will.current == 0.0) {
            interrupt(defender, "will_break"); // interrupts casts/channels unless cinematic_guard
        }
    }

    // -------- regenerate --------
    bool System::canStartRegenerate(const Combatant& c) const {
        return (!c.channel) && (c.gcdRemaining <= 0.0) && (c.health.current > 0.0);
    }

    bool System::startRegenerate(Combatant& c) {
        if (!canStartRegenerate(c)) return false;
        c.channelBuf = ChannelState{
            .abilityId = "player/common/Regenerate",
            .timeElapsed = 0.0,
            .timeMax = cfg.regenerateMaxTimeS,
            .interruptible = true,
            .healedSoFarHP = 0.0,
            .spentSoFarWill = 0.0
        };
        c.channel = &c.channelBuf;
        if (ev.onChannelStart) ev.onChannelStart(c, c.channel->abilityId.c_str());
        return true;
    }

    void System::stopChannel(Combatant& c, bool completed) {
        if (!c.channel) return;
        const std::string id = c.channel->abilityId;
        c.channel = nullptr;
        c.gcdRemaining = std::max(c.gcdRemaining, cfg.globalCooldownS); // "no cooldown (0.5s)" as GCD
        if (ev.onChannelEnd) ev.onChannelEnd(c, id.c_str(), completed);
    }

    // -------- boss helper --------
    void System::resolveInevitableNull(Combatant& boss, Combatant& target) {
        // Uninterruptible + cinematic_guard assumed in the content; we just resolve damage.
        if (boss.will.current == 0.0) {
            applyDamage(nullptr, target, 250.0);
        }
        else {
            applyDamage(nullptr, target, 9'999'999.0); // lethal script path
        }
    }

    // -------- utils --------
    void System::enterCombat(Combatant& c) {
        if (c.state != CombatState::InCombat) {
            c.state = CombatState::InCombat;
            if (ev.onEnterCombat) ev.onEnterCombat(c);
        }
        c.timeSinceHostileMs = 0;
    }

    void System::interrupt(Combatant& c, const char* reason) {
        // Interrupt cast if allowed (not cinematic-guarded)
        if (c.casting && c.casting->interruptible && !c.casting->cinematic_guard) {
            c.casting = nullptr;
            if (ev.onInterrupt) ev.onInterrupt(c, reason);
        }
        // Interrupt channel (separate from cast)
        if (c.channel && c.channel->interruptible) {
            stopChannel(c, false);
            if (ev.onInterrupt) ev.onInterrupt(c, reason);
        }
    }

    void System::tickRegen(Combatant& c, Seconds dtS) {
        if (c.health.current <= 0.0) return; // dead entities don't regen

        const bool ooc = (c.state == CombatState::OutOfCombat);

        const double hpFracPerSec = (ooc ? cfg.hpRegenPerSecOOCFrac * c.mods.hpRegenOCMul
            : cfg.hpRegenPerSecICFrac * c.mods.hpRegenICMul);
        const double willFracPerSec = (ooc ? cfg.willRegenPerSecOOCFrac * c.mods.willRegenOCMul
            : cfg.willRegenPerSecICFrac * c.mods.willRegenICMul);

        c.health.current = clampd(c.health.current + c.health.max * hpFracPerSec * dtS, 0.0, c.health.max);
        c.will.current = clampd(c.will.current + c.will.max * willFracPerSec * dtS, 0.0, c.will.max);
    }

    void System::tickChannel(Combatant& c, Seconds dtS) {
        ChannelState& ch = *c.channel;
        ch.timeElapsed = std::min(ch.timeMax, ch.timeElapsed + dtS);

        const double p = ch.timeElapsed / ch.timeMax; // [0..1]
        const double targetHeal = cfg.regenerateHealFracMaxHP * c.health.max * p;
        const double targetCost = cfg.regenerateCostFracMaxWill * c.will.max * p;

        const double addHeal = std::max(0.0, targetHeal - ch.healedSoFarHP);
        const double addCost = std::max(0.0, targetCost - ch.spentSoFarWill);

        // Spend Will first (proportional)
        const double affordable = std::min(addCost, c.will.current);
        c.will.current = clampd(c.will.current - affordable, 0.0, c.will.max);
        ch.spentSoFarWill += affordable;

        if (affordable < addCost) {
            // Partial proportional heal for the portion we could afford this tick
            const double ratio = (addCost <= 1e-12) ? 0.0 : (affordable / addCost);
            const double healed = addHeal * ratio;
            c.health.current = clampd(c.health.current + healed, 0.0, c.health.max);
            ch.healedSoFarHP += healed;
            stopChannel(c, false);
            return;
        }

        // Full increment this tick
        c.health.current = clampd(c.health.current + addHeal, 0.0, c.health.max);
        ch.healedSoFarHP += addHeal;

        if (nearlyZero(ch.timeMax - ch.timeElapsed)) {
            stopChannel(c, true);
        }
    }

} // namespace RFCombat
