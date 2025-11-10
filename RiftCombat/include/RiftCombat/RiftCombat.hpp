#pragma once
#include <cstdint>
#include <cstddef>
#include <string>

namespace RFCombat {

    using Seconds = double;

    enum class CombatState : uint8_t { InCombat, OutOfCombat };

    struct Vital {
        double current{ 0.0 };
        double max{ 0.0 };
    };

    struct StatMods {
        double hpRegenICMul = 1.0;
        double hpRegenOCMul = 1.0;
        double willRegenICMul = 1.0;
        double willRegenOCMul = 1.0;
        double onHitWillBaseMul = 1.0; // scales base on-hit Will gain
        double onHitWillStealMul = 1.0; // scales steal amount
    };

    struct CastState {
        std::string abilityId;
        Seconds timeElapsed{ 0.0 };
        Seconds timeMax{ 0.0 };
        bool interruptible{ false };
        bool cinematic_guard{ false };
    };

    struct ChannelState {
        std::string abilityId;
        Seconds timeElapsed{ 0.0 };
        Seconds timeMax{ 0.0 };
        bool   interruptible{ true };
        double healedSoFarHP{ 0.0 };
        double spentSoFarWill{ 0.0 };
    };

    struct Combatant {
        // Identity (optional)
        std::string id;
        std::string name;
        uint32_t    netId{ 0 }; // if you want to route events per-player

        // Vitals
        Vital  health;
        Vital  will;

        // Combat
        CombatState state{ CombatState::OutOfCombat };
        uint32_t    timeSinceHostileMs{ 0 }; // deterministic idle timer
        Seconds     gcdRemaining{ 0.0 };

        // Runtime buffs/gear scalars
        StatMods    mods{};

        // Casting/Channeling (owned by the combatant for simplicity)
        CastState* casting{ nullptr };
        ChannelState* channel{ nullptr };
        CastState     castBuf{};
        ChannelState  channelBuf{};
    };

    struct Config {
        // Timers
        Seconds exitCombatCooldownS = 2.5;

        // HP regen (fractions of max per SECOND)
        double  hpRegenPerSecOOCFrac = 1.0 / 5.0;   // 100% / 5s
        double  hpRegenPerSecICFrac = 1.0 / 15.0;  // 100% / 15s

        // Will regen (fractions of max per SECOND)
        double  willRegenPerSecICFrac = 1.0 / 4.0; // 100% / 4s (IC)
        double  willRegenPerSecOOCFrac = 1.0 / 4.0; // mirrors IC by default

        // GCD
        Seconds globalCooldownS = 0.5;

        // Basic attack MP loop
        double  baseOnHitWillFracOfSelfMax = 0.04; // 4% of attacker MaxWill
        double  stealOnHitWillFracOfTargetMax = 0.03; // 3% of defender MaxWill

        // Regenerate (channeled self-heal)
        Seconds regenerateMaxTimeS = 1.0;
        double  regenerateHealFracMaxHP = 0.25; // heals up to 25% MaxHP at full channel
        double  regenerateCostFracMaxWill = 0.25; // costs up to 25% MaxWill at full channel
    };

    struct Events {
        void (*onEnterCombat)(Combatant&) = nullptr;
        void (*onExitCombat) (Combatant&) = nullptr;
        void (*onInterrupt)  (Combatant&, const char* reason) = nullptr;
        void (*onChannelStart)(Combatant&, const char* abilityId) = nullptr;
        void (*onChannelEnd)  (Combatant&, const char* abilityId, bool completed) = nullptr;
    };

    // Deterministic, server-authoritative combat system
    struct System {
        Config cfg{};
        Events ev{};

        // Main tick (fixed dt recommended)
        void tick(Seconds dtS, Combatant* list, size_t count);

        // Gates
        void onAttackCommand(Combatant& actor, bool viable, bool inSafezone); // enter combat if viable && !safezone
        void applyDamage(Combatant* attacker, Combatant& defender, double amount); // damage gates both sides
        void basicAttackHit(Combatant& attacker, Combatant& defender); // base Will gain + steal; Will Break at 0

        // Regenerate (channeled self-heal)
        bool  canStartRegenerate(const Combatant& c) const;
        bool  startRegenerate(Combatant& c);
        void  stopChannel(Combatant& c, bool completed);

        // Boss helper
        void  resolveInevitableNull(Combatant& boss, Combatant& target); // applies 250 dmg if boss Will==0 else lethal

        // Utilities
        void  enterCombat(Combatant& c);
        void  interrupt(Combatant& c, const char* reason);

    private:
        // internals
        static inline double clampd(double v, double lo, double hi);
        static inline bool   nearlyZero(double v);

        void tickRegen(Combatant& c, Seconds dtS);
        void tickChannel(Combatant& c, Seconds dtS);
    };

} // namespace RFCombat
