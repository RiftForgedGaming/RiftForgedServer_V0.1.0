#include "pch.h"
#include "../../include/RiftAbilities/AbilityRuntime.hpp"
#include "../../include/RiftAbilities/AbilityData.hpp"
#include "../../include/RiftAbilities/RiftAbilitiesHooks.hpp"

// Your native ability headers
#include "../core/basic/BasicAttack.hpp"
#include "../core/player/riftstep/RiftStep.hpp"

using namespace RiftAbilitiesRuntime;   // ExecCtx, RegisterNativeHandler, PickVariant
using namespace RiftAbilitiesData;      // Ability, Variant
using namespace RiftAbilities;          // Hooks, Vec3, helpers

// -------- Basic Attack native wrapper ----------
static bool ExecBasicAttack(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver&) {
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 fwd = actor_forward_or_default(H, ctx.caster);

    float range = 2.5f;
    if (const Variant* V = PickVariant(A, ctx.weaponClass)) {
        if (V->rangeM > 0) range = V->rangeM;
    }

    if (H.raycast) {
        auto imp = H.raycast(ctx.caster, origin, make_ray_to(origin, fwd, range), (uint32_t)ctx.caster);
        if (imp.hit && H.apply_damage) {
            float base = 1.0f;
            if (H.get_class_base && !A.className.empty())
                base = H.get_class_base(ctx.caster, A.className.c_str());
            const float amt = std::max(0.f, A.tuning.scalarVsBase * base);
            H.apply_damage(ctx.caster, imp.hitEid, DamageSpec{ Dmg_Physical, amt, A.name });
            if (H.push_fx) H.push_fx(ctx.caster, AbilityFX{ origin, imp.hitPoint, "fx_basic_hit" });
            return true;
        }
    }
    return false;
}

// -------- Riftstep native wrapper ----------
static bool ExecRiftstep(const Ability& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver&) {
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 dir = ctx.aimDir.value_or(actor_forward_or_default(H, ctx.caster));

    float range = 6.0f;
    float radius = 0.45f;
    float height = 1.0f;
    float allowPen = 0.02f;
    if (A.riftstep.has_value()) {
        range = A.riftstep->maxRangeM;
        radius = A.riftstep->radiusM;
        height = A.riftstep->heightM;
        allowPen = A.riftstep->allowedPenM;
    }

    // Preferred: expose a hook that does your authoritative step move:
    // if (H.step_move_capsule && H.step_move_capsule(ctx.caster, dir, range, radius, height, allowPen, /*out*/finalPos)) { ... }
    // For now, emit FX only (no movement), so you can wire the hook later:
    if (H.push_fx) {
        auto to = make_ray_to(origin, dir, range);
        H.push_fx(ctx.caster, AbilityFX{ origin, to, "fx_riftstep" });
    }
    return true;
}

// -------- MSVC-safe static registrar ----------
struct NativeRegistrar {
    NativeRegistrar() {
        RegisterNativeHandler("BasicAttack", ExecBasicAttack);
        RegisterNativeHandler("Riftstep", ExecRiftstep);
    }
};
static NativeRegistrar g_register_native_adapters;
