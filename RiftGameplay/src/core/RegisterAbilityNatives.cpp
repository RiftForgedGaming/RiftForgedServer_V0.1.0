#include "pch.h"
#include "include/RiftGameplay/Gameplay.hpp"
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Combat.hpp"

using namespace RF;
using namespace RiftAbilities;
using namespace RiftGameplay;

static bool ExecBasicAttack(const AbilityDef& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver&)
{
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 fwd = actor_forward_or_default(H, ctx.caster);

    float range = 2.5f;
    if (const VariantDef* V = PickVariant(A, ctx.weaponClass))
        if (V->range_m > 0.0f) range = V->range_m;

    if (!H.raycast || !H.apply_damage) return false;

    auto imp = H.raycast(ctx.caster, origin, make_ray_to(origin, fwd, range), 0u);
    if (!imp.hit) return false;

    float base = 1.0f;
    if (H.get_class_base && !A.className.empty())
        base = H.get_class_base(ctx.caster, A.className.c_str());

    const float amt = std::max(0.0f, A.tuning.scalarVsBase * base);

    H.apply_damage(ctx.caster, imp.hitEid, DamageSpec{ RF::Dmg_Physical, amt, A.name.c_str() });

    if (H.push_fx)
        H.push_fx(ctx.caster, AbilityFX{ origin, imp.hitPoint, "fx_basic_hit" });

    return true;
}

static bool ExecRiftstep(const AbilityDef& A, const ExecCtx& ctx, const Hooks& H, const StatusResolver&)
{
    const Vec3 origin = actor_pos_or_zero(H, ctx.caster);
    const Vec3 dir = ctx.aimDir.value_or(actor_forward_or_default(H, ctx.caster));

    float range = 6.0f;
    if (A.riftstep.has_value())
        range = A.riftstep->max_range_m;

    if (H.push_fx) {
        auto to = make_ray_to(origin, dir, range);
        H.push_fx(ctx.caster, AbilityFX{ origin, to, "fx_riftstep" });
    }

    return true;
}

void RegisterAbilityNatives()
{
    RegisterNativeHandler("BasicAttack", ExecBasicAttack);
    RegisterNativeHandler("Riftstep", ExecRiftstep);
}
