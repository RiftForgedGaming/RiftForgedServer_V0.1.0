// RiftAbilitiesGate/include/RiftAbilitiesGate/AbilityExec.hpp
#pragma once
#include "include/RiftAbilitiesGate/Hooks.hpp"
#include "include/RiftAbilitiesGate/NativeRegistry.hpp" // if you use native entrypoints

namespace RiftAbilitiesRuntime {

    using Ability = RiftAbilities::AbilityDef;
    using Variant = RiftAbilities::VariantDef;
    using ExecCtx = RiftAbilities::ExecCtx;
    using Hooks = RiftAbilities::Hooks;
    using StatusResolver = RiftAbilities::StatusResolver;

    struct ExecTrace {
        std::uint32_t raycasts = 0;
        std::uint32_t sweeps = 0;
        std::uint32_t projectiles_spawned = 0;

        std::uint32_t damage_calls = 0;
        std::uint32_t status_applies = 0;

        std::uint32_t native_calls = 0;
        std::uint32_t data_calls = 0;
    };

    bool ExecuteDataDriven(
        const Ability& A,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR,
        ExecTrace* trace = nullptr
    );

    // If you want the native-first wrapper, keep it, otherwise delete it.
    inline bool ExecuteAbility(
        const Ability& A,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR,
        const NativeRegistry& reg,
        ExecTrace* trace = nullptr
    )
    {
        if (ExecuteNativeIfPresent(A, ctx, H, SR, reg)) {
            if (trace) trace->native_calls++;
            return true;
        }
        const bool ok = ExecuteDataDriven(A, ctx, H, SR, trace);
        if (trace && ok) trace->data_calls++;
        return ok;
    }

} // namespace RiftAbilitiesRuntime
