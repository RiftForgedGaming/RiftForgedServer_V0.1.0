#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "include/RiftGameSim/Events.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Entity.hpp" // Crucial for RF::Progression
#include "include/RiftAbilitiesGate/Hooks.hpp"
#include "include/RiftAbilitiesGate/AbilityExec.hpp"
#include "include/RiftAbilitiesGate/NativeRegistry.hpp"
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftBag/RiftBag.hpp"
#include "include/RiftState/RiftState.hpp" // Full definition needed for inline functions

// FORWARD DECLARATION: Fixes "RF has no member RiftState"
namespace RF { class RiftState; }

namespace RF::GameSim {

    using RF::EntityID;
    using RF::AbilityID;
    using RF::Tick;
    using RF::Vec3;

    using Hooks = RiftAbilities::Hooks;
    using Ability = RiftAbilities::AbilityDef;

    struct UseAbilityIntent {
        EntityID caster{};
        AbilityID ability{ 0 };
        std::string weaponClass;
        std::optional<Vec3> aimDir;
        std::optional<Vec3> aimPoint;
    };

    using Intent = std::variant<UseAbilityIntent>;

    struct GameplayContent {
        using FindAbilityFn = const Ability* (*)(const void* user, AbilityID id);
        const void* abilities_user{ nullptr };
        FindAbilityFn find_ability{ nullptr };
        const RiftAbilities::StatusResolver* statuses{ nullptr };
        const RiftAbilitiesRuntime::NativeRegistry* natives{ nullptr };
    };

    struct GameplayConfig {
        bool enforce_cooldown = true;
        bool enforce_will = true;
    };

    class Gameplay final {
    public:
        using Content = GameplayContent;
        using Config = GameplayConfig;

        // Note: Added RF::RiftState& here so it's available to the handlers
        Gameplay(RF::RiftState& state, Content content, const Hooks& hooks, Config cfg = {}, const RiftBag::Bag* bag = nullptr)
            : state_(state), content_(content), hooks_(&hooks), cfg_(cfg), bag_(bag) {
        }

        void enqueue(const Intent& in) { intents_.push_back(in); }
        void tick(Tick now);

        std::vector<Event> drain_events() {
            auto out = std::move(events_);
            events_.clear();
            return out;
        }

    private:
        bool handle_use_ability(const UseAbilityIntent& in, Tick now);

        // Fix: Removed 'Gameplay::' prefix inside member declaration
        bool is_valid_caster(EntityID caster, AbilityID abilityId);

        static const RiftAbilities::VariantDef* pick_variant_(const Ability& A, const std::string& weaponClass) {
            auto it = A.variants.find(weaponClass);
            if (it != A.variants.end()) return &it->second;
            it = A.variants.find("All");
            if (it != A.variants.end()) return &it->second;
            return nullptr;
        }

        static const RiftAbilities::StatusResolver& null_resolver_() {
            static RiftAbilities::StatusResolver r = [](const std::string&) -> std::optional<RiftAbilities::StatusInfo> { return std::nullopt; };
            return r;
        }

        static const RiftAbilitiesRuntime::NativeRegistry& empty_registry_() {
            static RiftAbilitiesRuntime::NativeRegistry reg{};
            return reg;
        }

    private:
        RF::RiftState& state_; // Reference to state for gating
        Content content_{};
        const Hooks* hooks_{ nullptr };
        Config cfg_{};
        const RiftBag::Bag* bag_{ nullptr };

        std::vector<Intent> intents_;
        std::vector<Event>  events_;
    };

} // namespace RF::GameSim

// -----------------------------------------------------------------------------
// IMPLEMENTATIONS (must be included after the class definition)
// -----------------------------------------------------------------------------

namespace RF::GameSim {

    inline bool Gameplay::is_valid_caster(EntityID caster, AbilityID abilityId) {
        // 1. Get Progression from State
        RF::Progression pr{};
        if (!state_.get_progression(caster, pr)) return false;

        // 2. Get Ascension Data
        RF::ECS::AscensionComponent asc{};
        if (!state_.get_ascension(caster, asc)) return false;

        // 3. Logic Gate
        (void)abilityId;
        return true;
    }

    inline bool Gameplay::handle_use_ability(const UseAbilityIntent& in, Tick now) {
        if (!hooks_) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::RuntimeFailed });
            return false;
        }

        // Pass arguments to match signature
        if (!is_valid_caster(in.caster, in.ability)) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::InvalidCaster });
            return false;
        }

        const Ability* def = (content_.find_ability && content_.abilities_user)
            ? content_.find_ability(content_.abilities_user, in.ability)
            : nullptr;

        if (!def) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::NoSuchAbility });
            return false;
        }

        if (!pick_variant_(*def, in.weaponClass)) {
            events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::NoVariantForWeapon });
            return false;
        }

        RiftAbilities::ExecCtx ctx{};
        ctx.caster = in.caster;
        ctx.target = RF::kInvalidEID;
        ctx.abilityId = in.ability;
        ctx.tick = now;
        ctx.aimDir = in.aimDir;
        ctx.weaponClass = in.weaponClass;

        const RiftAbilities::StatusResolver& SR = content_.statuses ? *content_.statuses : null_resolver_();
        const RiftAbilitiesRuntime::NativeRegistry& reg = content_.natives ? *content_.natives : empty_registry_();

        const bool ok = RiftAbilitiesRuntime::ExecuteAbility(*def, ctx, *hooks_, SR, reg, nullptr);

        if (ok) {
            events_.push_back(AbilityAcceptedEvent{ in.caster, in.ability });
            return true;
        }

        events_.push_back(AbilityDeniedEvent{ in.caster, in.ability, DenyReason::RuntimeFailed });
        return false;
    }

    inline void Gameplay::tick(Tick now) {
        for (const auto& it : intents_) {
            if (std::holds_alternative<UseAbilityIntent>(it)) {
                handle_use_ability(std::get<UseAbilityIntent>(it), now);
            }
        }
        intents_.clear();
    }

} // namespace RF::GameSim