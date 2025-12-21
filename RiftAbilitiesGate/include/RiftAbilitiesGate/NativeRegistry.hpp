#pragma once
#include <cstdint>
#include <string_view>
#include <unordered_map>

//#include "include/RiftAbilitiesGate/RiftAbilitiesGate.hpp" // ExecCtx, Hooks
#include "include/RiftAbilitiesGate/Hooks.hpp"
#include "include/RiftShared/Abilities/AbilityDef.hpp"        // AbilityDef, StatusResolver

namespace RiftAbilitiesRuntime {
    using Hooks = RiftAbilities::Hooks;
    using ExecCtx = RiftAbilities::ExecCtx;
    using Ability = RiftAbilities::AbilityDef;
    using StatusResolver = RiftAbilities::StatusResolver;

    using NativeFn = bool(*)(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR);

    inline std::uint32_t fnv1a32(std::string_view s)
    {
        std::uint32_t h = 2166136261u;
        for (unsigned char c : s) {
            h ^= std::uint32_t(c);
            h *= 16777619u;
        }
        return h;
    }

    class NativeRegistry {
    public:
        void register_handler(std::string_view handlerName, NativeFn fn)
        {
            byHash_[fnv1a32(handlerName)] = fn;
        }

        NativeFn find(std::string_view handlerName) const
        {
            auto it = byHash_.find(fnv1a32(handlerName));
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

} // namespace RiftAbilitiesRuntime
