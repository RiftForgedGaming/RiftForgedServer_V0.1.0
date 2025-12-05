#include "pch.h"
#include "include/RiftShared/Combat.hpp"
#include "../../include/RiftAbilities/AbilityRuntime.hpp"
#include "../../include/RiftAbilities/AbilityData.hpp"
#include "../../include/RiftAbilities/Hooks.hpp"
// Your native ability headers
#include "../core/basic/BasicAttack.hpp"
#include "../core/player/riftstep/RiftStep.hpp"

using namespace RiftAbilitiesRuntime;   // ExecCtx, RegisterNativeHandler, PickVariant
using namespace RiftAbilities;          // Hooks, Vec3, helpers

// -------- Basic Attack native wrapper ----------
static bool ExecBasicAttack(const Ability& A,
    const ExecCtx& ctx,
    const Hooks& H,
    const StatusResolver&)
{
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 fwd = actor_forward_or_default(H, ctx.caster);

    float range = 2.5f;
    if (const Variant* V = PickVariant(A, ctx.weaponClass)) {
        if (V->range_m > 0.0f)
            range = V->range_m;
    }

    if (!H.raycast || !H.apply_damage)
        return false;

    // Do NOT cast EntityID to uint32_t; let your raycast filter self by design
    auto imp = H.raycast(ctx.caster,
        origin,
        make_ray_to(origin, fwd, range),
        0u /* ignoreId */);

    if (!imp.hit)
        return false;

    float base = 1.0f;
    if (H.get_class_base && !A.className.empty()) {
        base = H.get_class_base(ctx.caster, A.className.c_str());
    }

    // AbilityTuning::scalarVsBase is a float you’ll add
    const float amt = std::max(0.0f, A.tuning.scalarVsBase * base);

    // DamageSpec third arg is const char* in your error -> use c_str()
    // Dmg_Physical must be defined somewhere in your damage flags (see below).
    H.apply_damage(ctx.caster,
        imp.hitEid,
        DamageSpec{ RF::Dmg_Physical, amt, A.name.c_str() });

    if (H.push_fx) {
        H.push_fx(ctx.caster, AbilityFX{ origin, imp.hitPoint, "fx_basic_hit" });
    }

    return true;
}

// -------- Riftstep native wrapper ----------
static bool ExecRiftstep(const Ability& A,
    const ExecCtx& ctx,
    const Hooks& H,
    const StatusResolver&)
{
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 dir = ctx.aimDir.value_or(actor_forward_or_default(H, ctx.caster));

    float range = 6.0f;
    float radius = 0.45f;
    float height = 1.0f;
    float allowPen = 0.02f;

    if (A.riftstep.has_value()) {
        range = A.riftstep->max_range_m;
        radius = A.riftstep->radius_m;
        height = A.riftstep->height_m;
        allowPen = A.riftstep->allowed_pen_m;
    }

    // TODO: wire proper move hook once it exists:
    // if (H.step_move_capsule && H.step_move_capsule(...)) { ... }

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
