#include "include/RiftGameplay/Gameplay.hpp"
#include "include/RiftGameplay/HooksManager.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftShared/Abilities/StatusTables.hpp"  // Include the StatusTables for static resolver

namespace RiftGameplay {

    Gameplay::Gameplay(Content content, Config cfg)
        : content_(std::move(content)), cfg_(cfg)
    {
    }

    void Gameplay::enqueue(const Intent& in)
    {
        intents_.push_back(in);
    }

    void Gameplay::tick(Tick now)
    {
        if (!content_.abilities) return;

        for (const auto& it : intents_) {
            if (const auto* ua = std::get_if<UseAbilityIntent>(&it)) {
                handle_use_ability(*ua, now);
            }
        }

        intents_.clear();
    }

    std::vector<Event> Gameplay::drain_events()
    {
        std::vector<Event> out;
        out.swap(events_);
        return out;
    }

    bool Gameplay::handle_use_ability(const UseAbilityIntent& in, Tick now)
    {
        // Ensure the ability exists in the ability pack
        if (!content_.abilities->is_valid(in.caster)) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::InvalidCaster });
            return false;
        }

        const auto& pack = *content_.abilities;  // Use abilities system
        auto it = pack.by_id.find(static_cast<std::uint32_t>(in.ability));
        if (it == pack.by_id.end()) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::NoSuchAbility });
            return false;
        }

        const RiftAbilities::AbilityDef& A = it->second;

        // Determine the weapon class, falling back to "All" if empty
        const std::string wc = in.weaponClass.empty() ? "All" : in.weaponClass;
        const RiftAbilities::VariantDef* V = RiftAbilitiesRuntime::PickVariant(A, wc);
        if (!V) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::NoVariantForWeapon });
            return false;
        }

        if (cfg_.enforce_cooldown) {
            const float rem = content_.abilities->cooldown_remaining_s(in.caster, in.ability, now);
            if (rem > 0.0f) {
                AbilityDeniedEvent ev{};
                ev.caster = in.caster;
                ev.ability = in.ability;
                ev.reason = DenyReason::OnCooldown;
                ev.cooldown_remaining_s = rem;
                events_.push_back(std::move(ev));
                return false;
            }
        }

        // Will cost validation and application
        const float willCost = A.will_cost;
        if (cfg_.enforce_will) {
            const float cur = content_.abilities->will(in.caster);
            if (cur + 1e-6f < willCost) {
                AbilityDeniedEvent ev{};
                ev.caster = in.caster;
                ev.ability = in.ability;
                ev.reason = DenyReason::InsufficientWill;
                ev.will_missing = std::max(0.0f, willCost - cur);
                events_.push_back(std::move(ev));
                return false;
            }
        }

        // Spend the will if needed
        if (willCost > 0.0f) {
            if (!content_.abilities->spend_will(in.caster, willCost)) {
                AbilityDeniedEvent ev{};
                ev.caster = in.caster;
                ev.ability = in.ability;
                ev.reason = DenyReason::InsufficientWill;
                events_.push_back(std::move(ev));
                return false;
            }
        }

        // Start cooldown if necessary
        if (A.cooldown_s > 0.0f) {
            content_.abilities->start_cooldown(in.caster, in.ability, now, A.cooldown_s);
        }

        events_.push_back(AbilityAcceptedEvent{ in.caster, in.ability });

        // Prepare the execution context
        RiftAbilitiesRuntime::ExecCtx ctx{};
        ctx.caster = in.caster;
        ctx.abilityId = static_cast<std::uint32_t>(in.ability);
        ctx.weaponClass = wc;
        ctx.tick = static_cast<std::uint64_t>(now);
        ctx.bossPhase = 0;
        ctx.aimDir = in.aimDir;
        ctx.aimPoint = in.aimPoint;

        // Create a static StatusResolver
        auto statusResolver = RiftAbilities::MakeStaticStatusResolver();

        // Instantiate the HooksManager and build hooks
        RiftGameplay::HooksManager hooksManager(content_.abilities, content_.statuses);
        const RiftAbilities::Hooks hooks = hooksManager.BuildHooks();

        // Execute the ability with the built hooks
        const bool ok = RiftAbilitiesRuntime::Execute(pack, ctx, hooks, statusResolver);
        if (!ok) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::RuntimeFailed });
            return false;
        }

        return true;
    }

} // namespace RiftGameplay
