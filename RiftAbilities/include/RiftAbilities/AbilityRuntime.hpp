// File: AbilityRuntime.hpp
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

#include "Hooks.hpp"
#include "AbilityData.hpp"

using namespace RF;

namespace RiftAbilitiesRuntime {

    using Hooks = RiftAbilities::Hooks;
    using Pack = RiftAbilities::AbilityPack;
    using Ability = RiftAbilities::AbilityDef;
    using Variant = RiftAbilities::VariantDef;
    using StatusResolver = RiftAbilities::StatusResolver;

    struct ExecCtx {
        EntityID           caster{};
        uint32_t           abilityId{ 0 };
        std::string        weaponClass;    // "Melee","Gun","Bow","Implement" or "All"
        uint64_t           tick{ 0 };
        int                bossPhase{ 0 };

        std::optional<Vec3> aimDir;
        std::optional<Vec3> aimPoint;
    };

    using NativeExecFn =
        std::function<bool(const Ability&, const ExecCtx&, const Hooks&, const StatusResolver&)>;

    bool Execute(const Pack& pack,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR);

    const Variant* PickVariant(const Ability& A, const std::string& wc);

    void RegisterNativeHandler(const std::string& name, NativeExecFn fn);
    void ClearNativeHandlers();

} // namespace RiftAbilitiesRuntime
