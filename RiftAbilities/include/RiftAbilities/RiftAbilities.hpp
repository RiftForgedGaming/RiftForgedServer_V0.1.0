#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "AbilityRuntime.hpp"
#include "Hooks.hpp"
#include "AbilityData.hpp"
namespace RiftAbilitiesRuntime {

    using Hooks = RiftAbilities::Hooks;
    using Pack = RiftAbilities::AbilityPack;
    using Ability = RiftAbilities::AbilityDef;
    using Variant = RiftAbilities::VariantDef;
    using StatusResolver = RiftAbilities::StatusResolver;

    // Main execution entry
    bool Execute(const Pack& pack,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR);

    // Weapon-class-specific variant selection
    const Variant* PickVariant(const Ability& A, const std::string& weaponClass);

    // Registration for native handlers (e.g. "riftstep", "vaelith_null_pulse")
    using NativeExecFn =
        std::function<bool(const Ability&, const ExecCtx&, const Hooks&, const StatusResolver&)>;

    void RegisterNativeHandler(const std::string& name, NativeExecFn fn);
    void ClearNativeHandlers();

} // namespace RiftAbilitiesRuntime
