// File: include/RiftAbilitiesGate/NativeRegistry.hpp
#pragma once
#include <cstdint>
#include <string_view>
#include <unordered_map>

#include "include/RiftAbilitiesGate/Hooks.hpp"
#include "include/RiftShared/Abilities/AbilityDef.hpp"        // AbilityDef, StatusResolver
#include "include/RiftShared/StableId.hpp"
namespace RiftAbilitiesRuntime {
    using Hooks = RiftAbilities::Hooks;
    using ExecCtx = RiftAbilities::ExecCtx;
    using Ability = RiftAbilities::AbilityDef;
    using StatusResolver = RiftAbilities::StatusResolver;

    using NativeFn = bool(*)(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR);

    class NativeRegistry {
    public:
        void register_handler(std::string_view handlerName, NativeFn fn)
        {
            byHash_[RF::Fnv1a32(handlerName)] = fn;
        }

        NativeFn find(std::string_view handlerName) const
        {
            auto it = byHash_.find(RF::Fnv1a32(handlerName));
            if (it == byHash_.end()) return nullptr;
            return it->second;
        }

    private:
        std::unordered_map<std::uint32_t, NativeFn> byHash_;
    };

    inline bool ExecuteNativeIfPresent(
        const Ability& A,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR,
        const NativeRegistry& reg)
    {
        if (!A.native.enabled) return false;
        if (A.native.handler_name.empty()) return false;

        NativeFn fn = reg.find(A.native.handler_name);
        if (!fn) return false;

        return fn(A, ctx, H, SR);
    }
    void RegisterAllNativeHandlers(NativeRegistry& reg);
} // namespace RiftAbilitiesRuntime
