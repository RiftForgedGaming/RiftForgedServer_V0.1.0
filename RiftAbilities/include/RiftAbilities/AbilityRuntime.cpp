
#include "pch.h"
#include "AbilityRuntime.hpp"
#include <algorithm>
#include <cmath>

namespace RiftAbilitiesRuntime {

    // ---------- internal helpers ----------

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

    static void apply_bundle_damage(const Hooks& H, RiftAbilities::EntityID src, RiftAbilities::EntityID tgt,
        const RiftAbilitiesData::Bundle& B,
        float base, const char* tag)
    {
        using namespace RiftAbilities;
        auto push = [&](uint32_t flag, float amount) {
            if (amount <= 0.f || !H.apply_damage) return;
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
        const RiftAbilitiesData::Ability& A,
        const RiftAbilitiesData::StatusResolver& SR,
        RiftAbilities::EntityID tgt,
        float base)
    {
        float mul = 1.f;
        for (auto& kv : A.tuning.consumeMuls) {
            const auto& name = kv.first;
            uint32_t sid = SR.toId ? SR.toId(name) : 0;
            if (!sid || !H.has_status) continue;
            if (H.has_status(tgt, sid)) {
                mul *= std::max(0.f, kv.second);
                if (H.remove_status) H.remove_status(tgt, sid);
            }
        }
        return base * mul;
    }

    static void apply_status_list(const Hooks& H,
        const RiftAbilitiesData::Ability& A,
        const RiftAbilitiesData::StatusResolver& SR,
        RiftAbilities::EntityID tgt)
    {
        if (!H.apply_status) return;
        for (const auto& name : A.applies) {
            uint32_t sid = SR.toId ? SR.toId(name) : 0;
            if (!sid) continue;
            float dur = 0.f, data = 0.f;
            if (auto it = A.applyExtra.find(name); it != A.applyExtra.end()) {
                dur = it->second.durationS;
                data = it->second.data;
            }
            else if (SR.defaults) {
                if (auto def = SR.defaults(name)) {
                    dur = def->durationS;
                    data = def->data;
                }
            }
            H.apply_status(tgt, sid, dur, data);
        }
    }

    const Variant* PickVariant(const Ability& A, const std::string& wc) {
        auto it = A.variants.find(wc);
        if (it != A.variants.end()) return &it->second;
        it = A.variants.find("All");
        return (it != A.variants.end()) ? &it->second : nullptr;
    }

    static float compute_base_damage(const Hooks& H, const Ability& A, RiftAbilities::EntityID caster, uint64_t tick) {
        float base = A.tuning.scalarVsBase;
        if (H.get_class_base && !A.className.empty()) {
            base *= H.get_class_base(caster, A.className.c_str());
        }
        // Crit
        if (RiftAbilities::roll_crit_or_false(H, caster, A.idHash, tick, A.critBonus)) {
            base *= RiftAbilities::crit_mul_or_default(H);
        }
        return base;
    }

    static RiftAbilities::Vec3 aim_origin(const Hooks& H, RiftAbilities::EntityID caster) {
        return RiftAbilities::actor_pos_or_zero(H, caster);
    }

    static RiftAbilities::Vec3 aim_direction(const Hooks& H, RiftAbilities::EntityID caster, const std::optional<RiftAbilities::Vec3>& overrideDir) {
        if (overrideDir) return *overrideDir;
        return RiftAbilities::actor_forward_or_default(H, caster);
    }

    // Pierce/hitscan helper: repeatedly raycast, moving origin past last hit a tiny epsilon.
    static void raycast_pierce_apply(const Hooks& H, const Ability& A,
        RiftAbilities::EntityID caster, float rangeM,
        const RiftAbilities::Vec3& from, const RiftAbilities::Vec3& dir,
        int pierceCount, float pierceScale,
        float baseDmg, const RiftAbilitiesData::Bundle& B,
        const StatusResolver& SR)
    {
        if (!H.raycast) return;
        using namespace RiftAbilities;
        Vec3 o = from;
        const Vec3 to = make_ray_to(from, dir, rangeM);
        int remaining = (pierceCount < 0) ? 9999 : pierceCount + 1; // -1 == infinite

        float scale = 1.f;
        uint32_t ignore = (uint32_t)caster;

        while (remaining-- > 0) {
            auto imp = H.raycast(caster, o, to, ignore);
            if (!imp.hit) break;
            EntityID tgt = imp.hitEid;
            float dmg = try_consume_statuses(H, A, SR, tgt, baseDmg * scale);
            apply_bundle_damage(H, caster, tgt, B, dmg, A.name.c_str());
            apply_status_list(H, A, SR, tgt);

            // Advance origin slightly to continue piercing
            o = RiftAbilities::v_add(imp.hitPoint, RiftAbilities::Vec3{ 0.01f,0.01f,0.01f });
            ignore = 0; // don't ignore anyone past the first, rely on geometry
            scale *= std::max(0.f, pierceScale);
            if (scale <= 0.f) break;
        }
    }

    // Chain helper: naive BFS using query_radial + get_actor_pos
    static void chain_apply(const Hooks& H, const Ability& A, RiftAbilities::EntityID caster,
        RiftAbilities::EntityID first, int maxJumps, float rangeM,
        const std::vector<float>& falloff, float baseDmg,
        const RiftAbilitiesData::Bundle& B,
        const StatusResolver& SR)
    {
        if (!H.apply_damage || !H.get_actor_pos || !H.query_radial) return;
        using namespace RiftAbilities;

        EntityID current = first;
        float scalar = (falloff.empty() ? 1.f : falloff[0]);

        for (int j = 0; j <= maxJumps; ++j) {
            // Hit current
            {
                float dmg = try_consume_statuses(H, A, SR, current, baseDmg * scalar);
                apply_bundle_damage(H, caster, current, B, dmg, A.name.c_str());
                apply_status_list(H, A, SR, current);
            }

            // Find next
            if (j == maxJumps) break;
            Vec3 center = H.get_actor_pos(current);
            auto hits = H.query_radial(caster, center, rangeM);
            EntityID next = 0;
            float bestDist = 1e9f;
            for (auto& h : hits) {
                if (h.eid == current || h.eid == caster) continue;
                if (h.dist < bestDist) { bestDist = h.dist; next = h.eid; }
            }
            if (!next) break;
            current = next;
            scalar = (j + 1 < (int)falloff.size()) ? falloff[j + 1] : scalar * 0.8f;
        }
    }

    // --------- main Execute() ---------

    bool Execute(const Pack& pack, const ExecCtx& ctx, const Hooks& H, const StatusResolver& SR) {
        auto it = pack.byId.find(ctx.abilityId);
        if (it == pack.byId.end()) return false;

        const Ability& A = it->second;

        // Special: Inevitable Null resolution rule is handled by your cast/resolve code.
        if (A.special.isInevitableNull && A.special.hasBossWillEqZeroRule && H.get_boss_will) {
            if (H.get_boss_will(ctx.caster) == 0) {
                // Server decides targets; here’s a no-op placeholder.
                // You might loop raid members and call H.apply_flat_damage(p, A.special.exactDamageIfBossWillZero).
            }
            return true;
        }

        // Resource + cooldown gating is expected above Execute(); we just apply effects.
        float base = compute_base_damage(H, A, ctx.caster, ctx.tick);
        const Variant* V = PickVariant(A, ctx.weaponClass);

        if (!V) return false;

        using namespace RiftAbilities;

        // Common origin/dir for projectiles/lines
        Vec3 origin = aim_origin(H, ctx.caster);
        Vec3 fwd = aim_direction(H, ctx.caster, ctx.aimDir);
        const float range = (V->rangeM > 0 ? V->rangeM : 25.0f);

        switch (V->kind) {
        case RiftAbilitiesData::DeliveryKind::MeleeHit: {
            // Use a tight cone or your own melee hook; here we rely on query_cone
            if (!H.query_cone) break;
            auto eids = H.query_cone(ctx.caster, std::max(2.5f, V->rangeM), std::max(10.f, V->arcDeg));
            if (!eids.empty()) {
                EntityID tgt = eids.front();
                float dmg = try_consume_statuses(H, A, SR, tgt, base);
                apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, tgt);
            }
        } break;

        case RiftAbilitiesData::DeliveryKind::Cone: {
            if (!H.query_cone) break;
            auto eids = H.query_cone(ctx.caster, V->rangeM, V->arcDeg);
            for (auto tgt : eids) {
                float dmg = try_consume_statuses(H, A, SR, tgt, base);
                apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, tgt);
            }
        } break;

        case RiftAbilitiesData::DeliveryKind::Radial: {
            if (!H.query_radial) break;
            auto hits = H.query_radial(ctx.caster, origin, V->radiusM);
            for (auto& h : hits) {
                float f = Hooks::LinearFalloff(h.dist, V->radiusM, std::clamp(V->minPct, 0.f, 1.f));
                float dmg = try_consume_statuses(H, A, SR, h.eid, base * f);
                apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, h.eid);
            }
        } break;

        case RiftAbilitiesData::DeliveryKind::Projectile: {
            if (!H.raycast) break;
            Vec3 to = ctx.aimPoint.value_or(make_ray_to(origin, fwd, range));
            auto imp = H.raycast(ctx.caster, origin, to, (uint32_t)ctx.caster);
            if (!imp.hit) break;

            EntityID tgt = imp.hitEid;
            float dmg = try_consume_statuses(H, A, SR, tgt, base);
            apply_bundle_damage(H, ctx.caster, tgt, A.tuning.bundle, dmg, A.name.c_str());
            apply_status_list(H, A, SR, tgt);

            // Burst at impact?
            if (V->burst.radiusM > 0.f && H.query_radial) {
                auto bursts = H.query_radial(ctx.caster, imp.hitPoint, V->burst.radiusM);
                for (auto& h : bursts) {
                    float f = Hooks::LinearFalloff(h.dist, V->burst.radiusM, std::clamp(V->burst.minPct, 0.f, 1.f));
                    if (h.eid == tgt) continue; // already hit as primary
                    float ad = try_consume_statuses(H, A, SR, h.eid, base * f);
                    apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, ad, A.name.c_str());
                    apply_status_list(H, A, SR, h.eid);
                }
            }
        } break;

        case RiftAbilitiesData::DeliveryKind::ProjectileLine: {
            // Hitscan with pierce logic (Void Lance etc.)
            raycast_pierce_apply(H, A, ctx.caster, range, origin, fwd,
                V->pierce.count, V->pierce.scale,
                base, A.tuning.bundle, SR);
            // NOTE: A1 fork when line crosses ShearRift strips should be handled by your env system.
        } break;

        case RiftAbilitiesData::DeliveryKind::RayBox: {
            // treat as short precise ray (Sunlance melee variant)
            raycast_pierce_apply(H, A, ctx.caster, std::max(2.5f, V->rangeM), origin, fwd,
                /*pierce*/0, /*scale*/1.f, base, A.tuning.bundle, SR);
        } break;

        case RiftAbilitiesData::DeliveryKind::ProjectileChain: {
            if (!H.raycast) break;
            Vec3 to = ctx.aimPoint.value_or(make_ray_to(origin, fwd, range));
            auto imp = H.raycast(ctx.caster, origin, to, (uint32_t)ctx.caster);
            if (!imp.hit) break;
            chain_apply(H, A, ctx.caster, imp.hitEid, std::max(0, A.chain.maxJumps),
                (A.chain.rangeM > 0 ? A.chain.rangeM : 8.f),
                A.chain.falloff, base, A.tuning.bundle, SR);
        } break;

        case RiftAbilitiesData::DeliveryKind::SelfCast:
        case RiftAbilitiesData::DeliveryKind::SelfPBAoE:
        case RiftAbilitiesData::DeliveryKind::PBAoE: {
            // Use A.aoe if present for PBAoE
            if (!H.query_radial) break;
            auto hits = H.query_radial(ctx.caster, origin, (A.aoe.radiusM > 0 ? A.aoe.radiusM : 4.f));
            for (auto& h : hits) {
                if (h.eid == ctx.caster) continue;
                float f = Hooks::LinearFalloff(h.dist, (A.aoe.radiusM > 0 ? A.aoe.radiusM : 4.f),
                    std::clamp(A.aoe.falloffMinPct > 0 ? A.aoe.falloffMinPct : 1.f, 0.f, 1.f));
                float dmg = try_consume_statuses(H, A, SR, h.eid, base * f);
                apply_bundle_damage(H, ctx.caster, h.eid, A.tuning.bundle, dmg, A.name.c_str());
                apply_status_list(H, A, SR, h.eid);
            }
        } break;

        default: break;
        }

        // (Optional) push FX
        if (H.push_fx) H.push_fx(ctx.caster, AbilityFX{ origin, RiftAbilities::v_add(origin, RiftAbilities::v_mul(fwd, range)), A.name });

        return true;
    }
    namespace {
        std::unordered_map<std::string, RiftAbilitiesRuntime::NativeExecFn>& NativeMap() {
            static std::unordered_map<std::string, RiftAbilitiesRuntime::NativeExecFn> m;
            return m;
        }
    }

    void RegisterNativeHandler(const std::string& name, NativeExecFn fn) {
        NativeMap()[name] = std::move(fn);
    }
    void ClearNativeHandlers() { NativeMap().clear(); }

} // namespace RiftAbilitiesRuntime
