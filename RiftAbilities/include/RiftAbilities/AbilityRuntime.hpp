#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <optional>
#include "RiftAbilitiesHooks.hpp"
#include "AbilityData.hpp"
#include "include/RiftState/RiftState.hpp"

namespace RiftAbilitiesRuntime {

    using Hooks = RiftAbilities::Hooks;
    using Vec3 = RiftAbilities::Vec3;
    using Pack = RiftAbilitiesData::Pack;
    using Ability = RiftAbilitiesData::Ability;
    using Variant = RiftAbilitiesData::Variant;
    using StatusResolver = RiftAbilitiesData::StatusResolver;

    struct ExecCtx {
        RiftAbilities::EntityID caster{};
        uint32_t abilityId{ 0 };
        std::string weaponClass;          // "Melee","Gun","Bow","Implement" or "All"
        uint64_t tick{ 0 };
        int bossPhase{ 0 };
        std::optional<Vec3> aimDir;
        std::optional<Vec3> aimPoint;
    };

    using NativeExecFn = std::function<bool(const Ability&, const ExecCtx&, const Hooks&, const StatusResolver&)>;

    bool Execute(const Pack& pack, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR);
    const Variant* PickVariant(const Ability& A, const std::string& wc);

    void RegisterNativeHandler(const std::string& name, NativeExecFn fn);
    void ClearNativeHandlers();

} // namespace RiftAbilitiesRuntime
