// File: AbilityRuntime.cpp
#include "pch.h"
#include "AbilityRuntime.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "include/RiftShared/Combat.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

using namespace RF;
using RiftAbilities::DamageSpec;   // assuming this lives in RiftAbilities

namespace RiftAbilitiesRuntime {

    using Bundle = RiftAbilities::DamageBundle;

    // Forward for native registry so Execute() can call it
    namespace {
        std::unordered_map<std::string, NativeExecFn>& NativeMap() {
            static std::unordered_map<std::string, NativeExecFn> m;
            return m;
        }
    }

    // ---------- helpers ----------

    static inline uint32_t school_flag_map(const std::string& school) {
        using namespace RiftAbilities;
        if (school == "Physical") return Dmg_Physical;
        if (school == "Radiant")  return Dmg_Radiant;
        if (school == "Shock")    return Dmg_Shock;
        if (school == "Nature")   return Dmg_Nature;
        if (school == "Frost")    return Dmg_Frost;
        if (school == "Void")     return Dmg_Void;
        return 0;
    }

    static void apply_bundle_damage(const Hooks& H,
        EntityID src,
        EntityID tgt,
        const Bundle& B,
        float base,
        const char* tag)
    {
        using namespace RiftAbilities;

        auto push = [&](uint32_t flag, float amount) {
            if (amount <= 0.0f || !H.apply_damage) return;
            H.apply_damage(src, tgt, DamageSpec{ flag, amount, tag });
            };

        push(Dmg_Physical, B.physical * base);
        push(Dmg_Radiant, B.radiant * base);
        push(Dmg_Shock, B.shock * base);
        push(Dmg_Nature, B.nature * base);
        push(Dmg_Frost, B.frost * base);
        push(Dmg_Void, B.voidd * base);
    }

    static float try_consume_statuses(const Hooks& H,
        const Ability& A,
        const StatusResolver& SR,
        EntityID tgt,
        float base)
    {
        float mul = 1.f;

        for (const auto& kv : A.tuning.consume_muls) {
            const auto& name = kv.first;
            float        m = kv.second;

            if (!SR) continue;
            auto info = SR(name);
            if (!info) continue;

            uint32_t sid = info->id;
            if (!sid || !H.has_status) continue;

            if (H.has_status(tgt, sid)) {
                mul *= std::max(0.f, m);
                if (H.remove_status) {
                    H.remove_status(tgt, sid);
                }
            }
        }

        return base * mul;
    }

    static void apply_status_list(const Hooks& H,
        const Ability& A,
        const StatusResolver& SR,
        EntityID tgt)
    {
        if (!H.apply_status || !SR) return;

        for (const auto& sa : A.applies) {
            auto info = SR(sa.name);
            if (!info) continue;

            uint32_t sid = info->id;
            if (!sid) continue;

            float dur = sa.duration_override_s.value_or(info->base_duration_s);
            float data = 0.0f; // placeholder until you define per-status data in schema

            H.apply_status(tgt, sid, dur, data);
        }
    }


    const Variant* PickVariant(const Ability& A, const std::string& wc) {
        auto it = A.variants.find(wc);
        if (it != A.variants.end()) return &it->second;

        it = A.variants.find("All");
        return (it != A.variants.end()) ? &it->second : nullptr;
    }

    static float compute_base_damage(const Hooks& H,
        const Ability& A,
        EntityID caster,
        uint64_t tick)
    {
        float base = A.tuning.scalarVsBase;

        if (H.get_class_base && !A.className.empty()) {
            base *= H.get_class_base(caster, A.className.c_str());
        }

        if (RiftAbilities::roll_crit_or_false(H, caster, A.id_hash, tick, A.crit_bonus)) {
            base *= RiftAbilities::crit_mul_or_default(H);
        }

        return base;
    }

    static Vec3 aim_origin(const Hooks& H,
        EntityID caster)
    {
        return RiftAbilities::actor_pos_or_zero(H, caster);
    }

    static Vec3 aim_direction(const Hooks& H,
        EntityID caster,
        const std::optional<Vec3>& overrideDir)
    {
        if (overrideDir) return *overrideDir;
        return RiftAbilities::actor_forward_or_default(H, caster);
    }

    static void raycast_pierce_apply(const Hooks& H,
        const Ability& A,
        EntityID caster,
        float rangeM,
        const Vec3& from,
        const Vec3& dir,
        int pierceCount,
        float pierceScale,
        float baseDmg,
        const Bundle& B,
        const StatusResolver& SR)
    {
        if (!H.raycast) return;
        using namespace RiftAbilities;

        Vec3 o = from;
        Vec3 to = make_ray_to(from, dir, rangeM);

        int   remaining = (pierceCount < 0) ? 9999 : (pierceCount + 1);
        float scale = 1.f;

        uint32_t ignore = 0;

        while (remaining-- > 0) {
            auto imp = H.raycast(caster, o, to, ignore);
            if (!imp.hit) break;

            EntityID tgt = imp.hitEid;

            float dmg = try_consume_statuses(H, A, SR, tgt, baseDmg * scale);
            apply_bundle_damage(H, caster, tgt, B, dmg, A.name.c_str());
            apply_status_list(H, A, SR, tgt);

            o = RiftAbilities::v_add(imp.hitPoint,
                Vec3{ 0.01f, 0.01f, 0.01f });

            ignore = 0;

            scale *= std::max(0.f, pierceScale);
            if (scale <= 0.f) break;
        }
    }

    static void chain_apply(const Hooks& H,
        const Ability& A,
        EntityID caster,
        EntityID first,
        int maxJumps,
        float rangeM,
        const std::vector<float>& falloff,
        float baseDmg,
        const Bundle& B,
        const StatusResolver& SR)
    {
        if (!H.apply_damage || !H.get_actor_pos || !H.query_radial) return;
        using namespace RiftAbilities;

        EntityID current = first;
        float    scalar = falloff.empty() ? 1.f : falloff[0];

        for (int j = 0; j <= maxJumps; ++j) {
            {
                float dmg = try_consume_statuses(H, A, SR, current, baseDmg * scalar);
                apply_bundle_damage(H, caster, current, B, dmg, A.name.c_str());
                apply_status_list(H, A, SR, current);
            }

            if (j == maxJumps) break;

            Vec3 center = H.get_actor_pos(current);
            auto hits = H.query_radial(caster, center, rangeM);

            bool    foundNext = false;
            EntityID next{};
            float   bestDist = 1e9f;

            for (auto& h : hits) {
                if (h.eid == current || h.eid == caster) continue;
                if (h.dist < bestDist) {
                    bestDist = h.dist;
                    next = h.eid;
                    foundNext = true;
                }
            }

            if (!foundNext) break;

            current = next;
            scalar = (j + 1 < static_cast<int>(falloff.size()))
                ? falloff[j + 1]
                : scalar * 0.8f;
        }
    }

    // --------- main Execute() ---------

    bool Execute(const Pack& pack,
        const ExecCtx& ctx,
        const Hooks& H,
        const StatusResolver& SR)
    {
        auto it = pack.by_id.find(ctx.abilityId);
        if (it == pack.by_id.end()) return false;

        const Ability& A = it->second;

        // Native override, e.g. Riftstep / Vaelith specials
        if (A.native.enabled) {
            auto& nm = NativeMap();
            auto  nh = nm.find(A.native.handler_name);
            if (nh != nm.end()) {
                if (nh->second(A, ctx, H, SR)) {
                    return true;
                }
            }
        }

        float base = compute_base_damage(H, A, ctx.caster, ctx.tick);
        const Variant* V = PickVariant(A, ctx.weaponClass);
        if (!V) return false;

        using namespace RiftAbilities;

        Vec3 origin = aim_origin(H, ctx.caster);
        Vec3 fwd = aim_direction(H, ctx.caster, ctx.aimDir);
        float range = (V->range_m > 0.f ? V->range_m : 25.0f);

        switch (V->kind) {
        case DeliveryKind::MeleeHit: {
            if (!H.query_cone) break;
            auto eids = H.query_cone(ctx.caster,
                std::max(2.5f, V->range_m),
                std::max(10.f, V->arc_deg));
            if (!eids.empty()) {
                EntityID tgt = eids.front();
                float dmg = try_consume_statuses(H, A, SR, tgt, base);
                apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, tgt);
            }
        } break;

        case DeliveryKind::Cone: {
            if (!H.query_cone) break;
            auto eids = H.query_cone(ctx.caster, V->range_m, V->arc_deg);
            for (auto tgt : eids) {
                float dmg = try_consume_statuses(H, A, SR, tgt, base);
                apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, tgt);
            }
        } break;

        case DeliveryKind::Radial: {
            if (!H.query_radial) break;
            auto hits = H.query_radial(ctx.caster, origin, V->radius_m);
            for (auto& h : hits) {
                float f = Hooks::LinearFalloff(
                    h.dist,
                    V->radius_m,
                    std::clamp(V->min_pct, 0.f, 1.f)
                );

                float dmg = try_consume_statuses(H, A, SR, h.eid, base * f);
                apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, h.eid);
            }
        } break;

        case DeliveryKind::Projectile: {
            if (!H.raycast) break;

            Vec3 to = ctx.aimPoint.value_or(make_ray_to(origin, fwd, range));
            auto imp = H.raycast(ctx.caster, origin, to, 0);
            if (!imp.hit) break;

            EntityID tgt = imp.hitEid;
            float dmg = try_consume_statuses(H, A, SR, tgt, base);
            apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
            apply_status_list(H, A, SR, tgt);

            if (V->burst_radius_m > 0.f && H.query_radial) {
                auto bursts = H.query_radial(ctx.caster, imp.hitPoint, V->burst_radius_m);
                for (auto& h : bursts) {
                    if (h.eid == tgt) continue;

                    float f = Hooks::LinearFalloff(
                        h.dist,
                        V->burst_radius_m,
                        std::clamp(V->burst_min_pct, 0.f, 1.f)
                    );

                    float ad = try_consume_statuses(H, A, SR, h.eid, base * f);
                    apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, ad, A.name.c_str());
                    apply_status_list(H, A, SR, h.eid);
                }
            }
        } break;

        case DeliveryKind::ProjectileLine: {
            raycast_pierce_apply(H, A, ctx.caster, range, origin, fwd,
                V->pierce_count,
                V->pierce_scale,
                base,
                A.tuning.bundle,
                SR);
        } break;

        case DeliveryKind::RayBox: {
            raycast_pierce_apply(H, A, ctx.caster,
                std::max(2.5f, V->range_m),
                origin,
                fwd,
                0,
                1.f,
                base,
                A.tuning.bundle,
                SR);
        } break;

        case DeliveryKind::ProjectileChain: {
            if (!H.raycast) break;

            Vec3 to = ctx.aimPoint.value_or(make_ray_to(origin, fwd, range));
            auto imp = H.raycast(ctx.caster, origin, to, 0);
            if (!imp.hit) break;

            chain_apply(H,
                A,
                ctx.caster,
                imp.hitEid,
                std::max(0, A.chain.max_jumps),
                (A.chain.range_m > 0.f ? A.chain.range_m : 8.f),
                A.chain.falloff,
                base,
                A.tuning.bundle,
                SR);
        } break;

        case DeliveryKind::SelfCast:
        case DeliveryKind::SelfPBAoE:
        case DeliveryKind::PBAoE: {
            if (!H.query_radial) break;

            float r = (A.aoe.radius_m > 0.f ? A.aoe.radius_m : 4.f);
            float min = (A.aoe.falloff_min_pct > 0.f ? A.aoe.falloff_min_pct : 1.f);
            min = std::clamp(min, 0.f, 1.f);

            auto hits = H.query_radial(ctx.caster, origin, r);
            for (auto& h : hits) {
                if (h.eid == ctx.caster) continue;

                float f = Hooks::LinearFalloff(h.dist, r, min);
                float dmg = try_consume_statuses(H, A, SR, h.eid, base * f);
                apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, h.eid);
            }
        } break;

        default:
            break;
        }

        if (H.push_fx) {
            AbilityFX fx{
                origin,
                RiftAbilities::v_add(origin, RiftAbilities::v_mul(fwd, range)),
                A.name
            };
            H.push_fx(ctx.caster, fx);
        }

        return true;
    }

    // ---------- native handler registry ----------

    void RegisterNativeHandler(const std::string& name, NativeExecFn fn) {
        NativeMap()[name] = std::move(fn);
    }

    void ClearNativeHandlers() {
        NativeMap().clear();
    }

} // namespace RiftAbilitiesRuntime
