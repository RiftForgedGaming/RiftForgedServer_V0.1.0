// =====================================================
// RiftCombat_Bench.cpp  —  Deterministic bench for RiftCombat
// Build: VS2022 (/std:c++20). Single TU.
// =====================================================

#define NOMINMAX
#include <cstdint>
#include <cstdio>
#include <string>
#include <algorithm>
#include <cassert>

static inline double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

#define RF_ASSERT(expr) do { if(!(expr)) { \
    std::printf("[ASSERT] %s:%d  %s FAILED\n", __FILE__, __LINE__, #expr); std::fflush(stdout); std::abort(); } } while(0)
#define LOG(...) do { std::printf(__VA_ARGS__); std::printf("\n"); } while(0)

namespace RFCombat {
    using Seconds = double;
    enum class CombatState : uint8_t { InCombat, OutOfCombat };

    struct Vital { double current = 0.0, max = 0.0; };
    struct StatMods {
        double hpRegenICMul = 1.0, hpRegenOCMul = 1.0, willRegenICMul = 1.0, willRegenOCMul = 1.0;
        double onHitWillBaseMul = 1.0, onHitWillStealMul = 1.0;
    };

    struct CastState { std::string abilityId; Seconds timeElapsed = 0, timeMax = 0; bool interruptible = false, cinematic_guard = false; };
    struct ChannelState { std::string abilityId; Seconds timeElapsed = 0, timeMax = 0; bool interruptible = true; double healedSoFarHP = 0, spentSoFarWill = 0; };

    struct Combatant {
        std::string id, name;
        Vital health, will;
        CombatState state = CombatState::OutOfCombat;
        Seconds timeSinceHostile = 0.0, gcdRemaining = 0.0;
        StatMods mods{};
        CastState* casting = nullptr;
        ChannelState* channel = nullptr;
        ChannelState channelBuf{};
        CastState    castBuf{};
    };

    struct Config {
        Seconds exitCombatCooldownS = 2.50;
        double  hpRegenPerSecOOCFrac = 1.0 / 5.0, hpRegenPerSecICFrac = 1.0 / 15.0;
        double  willRegenPerSecICFrac = 1.0 / 4.0, willRegenPerSecOOCFrac = 1.0 / 4.0;
        Seconds globalCooldownS = 0.5;
        double  baseOnHitWillFracOfSelfMax = 0.04, stealOnHitWillFracOfTargetMax = 0.03;
        Seconds regenerateMaxTimeS = 1.0;
        double  regenerateHealFracMaxHP = 0.25, regenerateCostFracMaxWill = 0.25;
    };

    struct Events {
        void (*onEnterCombat)(Combatant&) = nullptr;
        void (*onExitCombat) (Combatant&) = nullptr;
        void (*onInterrupt)  (Combatant&, const char*) = nullptr;
        void (*onChannelStart)(Combatant&, const char*) = nullptr;
        void (*onChannelEnd)  (Combatant&, const char*, bool) = nullptr;
    };

    struct System {
        Config cfg{};
        Events ev{};
        static inline bool nearlyZero(double v) { return std::abs(v) <= 1e-8; }

        void tick(double dtS, Combatant* list, size_t count) {
            for (size_t i = 0; i < count; ++i) {
                auto& c = list[i];
                c.gcdRemaining = std::max(0.0, c.gcdRemaining - dtS);
                if (c.channel) tickChannel(c, dtS);
                tickRegen(c, dtS);
                if (c.state == CombatState::InCombat) {
                    c.timeSinceHostile += dtS;
                    if (c.timeSinceHostile >= cfg.exitCombatCooldownS) {
                        c.state = CombatState::OutOfCombat;
                        c.timeSinceHostile = 0.0;
                        if (ev.onExitCombat) ev.onExitCombat(c);
                    }
                }
            }
        }

        // attack cmd gate: viable & not safezone => enter combat immediately
        void onAttackCommand(Combatant& actor, bool viable, bool inSafezone) {
            if (viable && !inSafezone) enterCombat(actor);
        }

        // damage gates both
        void applyDamage(Combatant* attacker, Combatant& defender, double amount) {
            if (attacker) enterCombat(*attacker);
            enterCombat(defender);
            if (defender.health.current <= 0.0) return;
            defender.health.current = clampd(defender.health.current - amount, 0.0, defender.health.max);
            if (defender.channel) interrupt(defender, "damage");
        }

        void basicAttackHit(Combatant& attacker, Combatant& defender) {
            enterCombat(attacker); enterCombat(defender);
            const double baseGain = cfg.baseOnHitWillFracOfSelfMax * attacker.will.max * attacker.mods.onHitWillBaseMul;
            const double stealCap = cfg.stealOnHitWillFracOfTargetMax * defender.will.max * attacker.mods.onHitWillStealMul;
            const double before = defender.will.current;
            const double steal = std::min(stealCap, defender.will.current);
            defender.will.current = clampd(defender.will.current - steal, 0.0, defender.will.max);
            attacker.will.current = clampd(attacker.will.current + baseGain + steal, 0.0, attacker.will.max);
            if (before > 0.0 && defender.will.current == 0.0) interrupt(defender, "will_break");
        }

        bool canStartRegenerate(const Combatant& c) const { return !c.channel && c.gcdRemaining <= 0.0 && c.health.current > 0.0; }
        bool startRegenerate(Combatant& c) {
            if (!canStartRegenerate(c)) return false;
            c.channelBuf = ChannelState{ "player/common/Regenerate", 0.0, cfg.regenerateMaxTimeS, true, 0.0, 0.0 };
            c.channel = &c.channelBuf;
            if (ev.onChannelStart) ev.onChannelStart(c, c.channel->abilityId.c_str());
            return true;
        }
        void stopChannel(Combatant& c, bool completed) {
            if (!c.channel) return;
            const std::string id = c.channel->abilityId;
            c.channel = nullptr;
            c.gcdRemaining = std::max(c.gcdRemaining, cfg.globalCooldownS);
            if (ev.onChannelEnd) ev.onChannelEnd(c, id.c_str(), completed);
        }

        void resolveInevitableNull(Combatant& boss, Combatant& target) {
            if (boss.will.current == 0.0) applyDamage(nullptr, target, 250.0);
            else applyDamage(nullptr, target, 9'999'999.0);
        }

        void enterCombat(Combatant& c) {
            if (c.state != CombatState::InCombat) { c.state = CombatState::InCombat; if (ev.onEnterCombat) ev.onEnterCombat(c); }
            c.timeSinceHostile = 0.0;
        }

        void tickRegen(Combatant& c, double dtS) {
            if (c.health.current <= 0.0) return;
            const bool ooc = (c.state == CombatState::OutOfCombat);
            const double hpFrac = (ooc ? cfg.hpRegenPerSecOOCFrac * c.mods.hpRegenOCMul : cfg.hpRegenPerSecICFrac * c.mods.hpRegenICMul);
            const double wpFrac = (ooc ? cfg.willRegenPerSecOOCFrac * c.mods.willRegenOCMul : cfg.willRegenPerSecICFrac * c.mods.willRegenICMul);
            c.health.current = clampd(c.health.current + c.health.max * hpFrac * dtS, 0.0, c.health.max);
            c.will.current = clampd(c.will.current + c.will.max * wpFrac * dtS, 0.0, c.will.max);
        }

        void tickChannel(Combatant& c, double dtS) {
            auto& ch = *c.channel;
            ch.timeElapsed = std::min(ch.timeMax, ch.timeElapsed + dtS);
            const double p = ch.timeElapsed / ch.timeMax;
            const double targetHeal = cfg.regenerateHealFracMaxHP * c.health.max * p;
            const double targetCost = cfg.regenerateCostFracMaxWill * c.will.max * p;
            const double addHeal = std::max(0.0, targetHeal - ch.healedSoFarHP);
            const double addCost = std::max(0.0, targetCost - ch.spentSoFarWill);
            const double affordable = std::min(addCost, c.will.current);
            c.will.current = clampd(c.will.current - affordable, 0.0, c.will.max);
            ch.spentSoFarWill += affordable;
            if (affordable < addCost) {
                const double ratio = (addCost <= 1e-12) ? 0.0 : (affordable / addCost);
                const double healed = addHeal * ratio;
                c.health.current = clampd(c.health.current + healed, 0.0, c.health.max);
                ch.healedSoFarHP += healed;
                stopChannel(c, false);
                return;
            }
            c.health.current = clampd(c.health.current + addHeal, 0.0, c.health.max);
            ch.healedSoFarHP += addHeal;
            if (nearlyZero(ch.timeMax - ch.timeElapsed)) stopChannel(c, true);
        }

        void interrupt(Combatant& c, const char* reason) {
            if (c.casting && c.casting->interruptible && !c.casting->cinematic_guard) {
                c.casting = nullptr;
                if (ev.onInterrupt) ev.onInterrupt(c, reason);
            }
            if (c.channel && c.channel->interruptible) {
                stopChannel(c, false);
                if (ev.onInterrupt) ev.onInterrupt(c, reason);
            }
        }
    };
} // namespace RFCombat

using namespace RFCombat;
static void PrintEnter(Combatant& c) { LOG("[event] ENTER combat: %s", c.name.c_str()); }
static void PrintExit(Combatant& c) { LOG("[event] EXIT  combat: %s", c.name.c_str()); }
static void PrintIntr(Combatant& c, const char* r) { LOG("[event] INTERRUPT %s  reason=%s", c.name.c_str(), r); }
static void PrintChS(Combatant& c, const char* id) { LOG("[event] CHANNEL START %s  %s", c.name.c_str(), id); }
static void PrintChE(Combatant& c, const char* id, bool done) { LOG("[event] CHANNEL END   %s  %s  completed=%d", c.name.c_str(), id, (int)done); }

static void RunTicks(System& sys, Combatant* list, size_t n, int ticks, int dt_ms) {
    const double dtS = dt_ms / 1000.0;
    for (int i = 0; i < ticks; ++i) sys.tick(dtS, list, n);
}

int main() {
    System sys;
    sys.ev.onEnterCombat = &PrintEnter;
    sys.ev.onExitCombat = &PrintExit;
    sys.ev.onInterrupt = &PrintIntr;
    sys.ev.onChannelStart = &PrintChS;
    sys.ev.onChannelEnd = &PrintChE;

    Combatant player{ .id = "p1", .name = "Player", .health{200,250}, .will{20,40} };
    Combatant enemy{ .id = "e1", .name = "TrainingDummy", .health{500,500}, .will{50,50} };
    Combatant boss{ .id = "boss_vaelith", .name = "Vaelith", .health{999999,999999}, .will{1000,1000} };
    Combatant list[] = { player, enemy, boss };

    LOG("=== Scenario 1: OOC regen for 3s ===");
    list[0].health.current = 100.0; list[0].will.current = 10.0;
    RunTicks(sys, list, 3, 3000 / 50, 50);
    LOG("Player HP=%.1f/%.1f Will=%.1f/%.1f", list[0].health.current, list[0].health.max, list[0].will.current, list[0].will.max);
    RF_ASSERT(list[0].health.current == list[0].health.max);
    RF_ASSERT(list[0].will.current == list[0].will.max);

    LOG("\n=== Scenario 2: Attack command in SAFEZONE should NOT start combat ===");
    sys.onAttackCommand(list[0], /*viable=*/true, /*inSafezone=*/true);
    RF_ASSERT(list[0].state == CombatState::OutOfCombat);
    LOG("Player still OOC as expected.");

    LOG("\n=== Scenario 3: Attack command OUTSIDE safezone gates combat immediately ===");
    sys.onAttackCommand(list[0], /*viable=*/true, /*inSafezone=*/false);
    RF_ASSERT(list[0].state == CombatState::InCombat);
    LOG("Player is InCombat due to viable attack outside safezone.");

    LOG("\n=== Scenario 4: Basic attack loop — Will base gain + steal, Will Break at 0 ===");
    list[1].will.current = list[1].will.max; // 50
    int hits = 0; while (list[1].will.current > 0.0 && hits < 100) { sys.basicAttackHit(list[0], list[1]); ++hits; }
    LOG("Hits to drain enemy Will to 0: %d", hits);
    RF_ASSERT(list[1].will.current == 0.0);

    // === Scenario 5: Regenerate — start, half-second damage interrupt ===
    list[0].health.current = 100.0;
    list[0].will.current = 40.0;

    RF_ASSERT(sys.startRegenerate(list[0]));
    RunTicks(sys, list, std::size(list), 10, 50); // 0.5s
    sys.applyDamage(&list[1], list[0], 1.0);

    LOG("Post-interrupt: HP=%.2f, Will=%.2f", list[0].health.current, list[0].will.current);
    RF_ASSERT(list[0].channel == nullptr && list[0].gcdRemaining > 0.0);

    // Expected values (include passive IC regen over 0.5s)
    const double dt = 0.5;
    const double hp_chan = 0.25 * 0.5 * list[0].health.max;              // 12.5% of MaxHP = 31.25
    const double hp_regen = (list[0].health.max / 15.0) * dt;              // 8.333...
    const double hp_exp = 100.0 + hp_chan + hp_regen - 1.0;              // ~138.583
    const double will_cost = 0.25 * 0.5 * list[0].will.max;                 // 5.0
    const double will_reg = (list[0].will.max / 4.0) * dt;               // 5.0
    const double will_exp = 40.0 - will_cost + will_reg;                   // 40.0

    const double eps = 0.6; // tolerance
    RF_ASSERT(std::abs(list[0].health.current - hp_exp) <= eps);
    RF_ASSERT(std::abs(list[0].will.current - will_exp) <= eps);
    LOG("Scenario 5 Passed");

    LOG("\n=== Scenario 6: Exit combat after 2.5s idle ===");
    RF_ASSERT(list[0].state == CombatState::InCombat);
    RunTicks(sys, list, std::size(list), 2600 / 50, 50);
    RF_ASSERT(list[0].state == CombatState::OutOfCombat);
    RF_ASSERT(list[1].state == CombatState::OutOfCombat);
    LOG("Both exited combat as expected.");

    LOG("\n=== Scenario 7: Vaelith Inevitable Null conditional ===");
    list[0].health.current = list[0].health.max;
    list[2].will.current = 0.0;
    sys.resolveInevitableNull(list[2], list[0]);
    LOG("Player after Null (boss Will=0): HP=%.1f", list[0].health.current);
    RF_ASSERT(list[0].health.current == 0.0);

    LOG("\nAll scenarios passed.\n");
    return 0;
}
