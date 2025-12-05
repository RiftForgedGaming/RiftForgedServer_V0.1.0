// File: RiftTypes/src/CombatCalcs/CombatCalcs.cpp
#include "pch.h"
#include "../../include/CombatCalcs/CombatCalcs.hpp"

#include <cmath>
#include <vector>

#include "include/RiftAbilities/AbilityRuntime.hpp"   // RiftAbilitiesRuntime::{Execute, Pack, ExecCtx, StatusResolver}
#include "include/RiftShard/ShardWorld.hpp"           // rshard::ShardWorld, RaycastWorldQuery/Hit
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Combat.hpp"
#include "include/RiftShared/Entity.hpp"              // StatsComponent
#include "include/RiftShared/Statuses.hpp"            // StatusComponent, helpers
#include "../../include/GlobalCalcs/GlobalFunctions.hpp" // RF::apply_damage, spend_will etc.

namespace RF::Calcs::Combat {

    using RF::EntityID;
    using RF::Vec3;
    using RF::Transform;

    using RiftAbilitiesRuntime::Pack;
    using RiftAbilitiesRuntime::ExecCtx;
    using RiftAbilitiesRuntime::StatusResolver;

    using Hooks = RiftAbilities::Hooks;
    using RadialHit = RiftAbilities::RadialHit;
    using ARaycastHit = RiftAbilities::RaycastHit;

    // --------------------------------------------------------------
    // Hook construction from RiftState + ShardWorld
    // --------------------------------------------------------------
    static Hooks BuildHooks(RF::RiftState& state, rshard::ShardWorld& shard)
    {
        Hooks H{};

        // ---------- Class scaling (stub for now) ----------
        H.get_class_base = [&state](EntityID caster, const char* className) -> float {
            (void)state;
            (void)caster;
            (void)className;
            return 1.0f;
            };

        // ---------- Status hooks ----------
        H.has_status = [&state](EntityID eid, std::uint32_t sid) -> bool {
            RF::StatusComponent sc{};
            if (!state.get_status_component(eid, sc)) {
                return false;
            }
            return RF::has_status(sc, sid);
            };

        H.remove_status = [&state](EntityID eid, std::uint32_t sid) {
            RF::StatusComponent sc{};
            if (!state.get_status_component(eid, sc)) {
                return;
            }
            RF::remove_status(sc, sid);
            state.set_status_component(eid, sc);
            };
        H.apply_status = [&state](EntityID eid,
            std::uint32_t sid,
            float duration_s,
            float data) {
                RF::StatusComponent sc{};
                // Treat missing as empty component.
                state.get_status_component(eid, sc);

                // Default semantics: refresh existing, otherwise insert.
                RF::upsert_status(sc, sid, duration_s, data, /*refresh=*/true);

                state.set_status_component(eid, sc);
            };


        // ---------- Damage application ----------
        H.apply_damage = [&state](EntityID src,
            EntityID tgt,
            const RF::DamageSpec& spec) {
                RF::Calcs::Combat::ApplyDamage(state, src, tgt, spec);  // <-- pass src + tgt
            };

        // ---------- Spatial: actor position ----------
        H.get_actor_pos = [&state](EntityID eid) -> Vec3 {
            Transform xf{};
            if (!state.get_transform(eid, xf)) {
                return Vec3{ 0.0f, 0.0f, 0.0f };
            }
            return Vec3{ xf.px, xf.py, xf.pz };
            };

        // ---------- Spatial: actor forward ----------
        H.get_actor_forward = [&state](EntityID /*eid*/) -> Vec3 {
            (void)state;
            // TODO: derive from Transform orientation when you wire rotation in.
            return Vec3{ 1.0f, 0.0f, 0.0f };
            };

        // ---------- Spatial: radial query (AOI + 3D distance check) ----------
        H.query_radial = [&state, &shard](EntityID /*caster*/,
            const Vec3& center,
            float radius) -> std::vector<RadialHit>
            {
                std::vector<std::uint32_t> rawEids;
                rawEids.reserve(64);

                // AOI is 2D (x,y); z handled per-entity.
                shard.queryAOI(center.x, center.y, radius, 1024u, rawEids);

                std::vector<RadialHit> out;
                out.reserve(rawEids.size());

                for (std::uint32_t raw : rawEids) {
                    EntityID eid{ raw };

                    Transform xf{};
                    if (!state.get_transform(eid, xf)) {
                        continue;
                    }

                    Vec3 pos{ xf.px, xf.py, xf.pz };
                    const float dx = pos.x - center.x;
                    const float dy = pos.y - center.y;
                    const float dz = pos.z - center.z;
                    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

                    if (dist <= radius) {
                        RadialHit h{};
                        h.eid = eid;
                        h.dist = dist;
                        out.push_back(h);
                    }
                }

                return out;
            };

        // ---------- Spatial: cone query (AOI + angle filter) ----------
        H.query_cone = [&state, &shard](EntityID caster,
            float rangeM,
            float arcDeg) -> std::vector<EntityID>
            {
                Transform casterXf{};
                Vec3 origin{ 0.0f, 0.0f, 0.0f };
                if (state.get_transform(caster, casterXf)) {
                    origin = Vec3{ casterXf.px, casterXf.py, casterXf.pz };
                }

                // TODO: replace with real orientation from Transform
                Vec3 forward{ 1.0f, 0.0f, 0.0f };
                float fLen = std::sqrt(forward.x * forward.x +
                    forward.y * forward.y +
                    forward.z * forward.z);
                if (fLen > 0.0f) {
                    const float inv = 1.0f / fLen;
                    forward.x *= inv;
                    forward.y *= inv;
                    forward.z *= inv;
                }

                std::vector<std::uint32_t> rawEids;
                rawEids.reserve(64);
                shard.queryAOI(origin.x, origin.y, rangeM, 1024u, rawEids);

                std::vector<EntityID> out;
                out.reserve(rawEids.size());

                constexpr float kPi = 3.14159265358979323846f;
                const float halfArcRad = 0.5f * arcDeg * (kPi / 180.0f);
                const float cosMax = std::cos(halfArcRad);

                for (std::uint32_t raw : rawEids) {
                    if (raw == caster.v) {
                        continue;
                    }

                    EntityID eid{ raw };
                    Transform xf{};
                    if (!state.get_transform(eid, xf)) {
                        continue;
                    }

                    Vec3 pos{ xf.px, xf.py, xf.pz };
                    Vec3 to{
                        pos.x - origin.x,
                        pos.y - origin.y,
                        pos.z - origin.z
                    };

                    float len = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
                    if (len <= 0.0f || len > rangeM) {
                        continue;
                    }

                    const float invLen = 1.0f / len;
                    to.x *= invLen;
                    to.y *= invLen;
                    to.z *= invLen;

                    const float dot = to.x * forward.x +
                        to.y * forward.y +
                        to.z * forward.z;
                    if (dot >= cosMax) {
                        out.push_back(eid);
                    }
                }

                return out;
            };

        // ---------- Spatial: hitscan raycast using ShardWorld::raycastWorld ----------
        H.raycast = [&shard](EntityID /*caster*/,
            const Vec3& from,
            const Vec3& to,
            std::uint32_t ignoreEid) -> ARaycastHit
            {
                ARaycastHit out{};

                Vec3 dir{
                    to.x - from.x,
                    to.y - from.y,
                    to.z - from.z
                };

                float len = std::sqrt(dir.x * dir.x +
                    dir.y * dir.y +
                    dir.z * dir.z);
                if (len <= 0.0f) {
                    return out;
                }

                const float invLen = 1.0f / len;
                dir.x *= invLen;
                dir.y *= invLen;
                dir.z *= invLen;

                rshard::RaycastWorldQuery q{};
                q.originW = from;
                q.dirUnitW = dir;
                q.maxDist = len;
                q.ignoreEid = ignoreEid;

                rshard::RaycastWorldHit hit{};
                if (!shard.raycastWorld(q, hit) || !hit.hit) {
                    return out;
                }

                out.hit = true;
                out.hitEid = EntityID{ hit.eid };
                out.hitPoint = hit.pointW;
                return out;
            };

        // Crit, boss_will, FX remain unbound for now.

        return H;
    }

    // --------------------------------------------------------------
    // Public entry: Execute an ability using the runtime
    // --------------------------------------------------------------
    bool ExecuteAbility(
        RF::RiftState& state,
        rshard::ShardWorld& shard,
        const Pack& pack,
        const ExecCtx& ctx,
        const StatusResolver& SR)
    {
        Hooks H = BuildHooks(state, shard);
        return RiftAbilitiesRuntime::Execute(pack, ctx, H, SR);
    }

    bool ApplyDamage(
        RF::RiftState& state,
        EntityID       src,
        EntityID       tgt,
        const DamageSpec& spec)
    {
        (void)src; // kept for future on-hit logic / threat, etc.

        StatsComponent stats{};
        if (!state.get_stats(tgt, stats)) {
            return false;
        }

        float finalAmount = spec.amount;

        // ---- Status-based taken multipliers ----
        RF::StatusComponent sc{};
        const bool hasStatusComp = state.get_status_component(tgt, sc);

        if (hasStatusComp) {
            // Searing: extra Radiant taken
            if ((spec.flags & Dmg_Radiant) && RF::has_status(sc, 4097u)) {
                finalAmount *= 1.08f;
            }

            // ShockVulnerable: extra Shock taken
            if ((spec.flags & Dmg_Shock) && RF::has_status(sc, 4103u)) {
                finalAmount *= 1.15f;
            }

            // BriefBrittle: next non-basic Frost ability gets bonus, then consume
            if ((spec.flags & Dmg_Frost) && RF::has_status(sc, 4101u)) {
                finalAmount *= 1.10f;
                RF::remove_status(sc, 4101u);
                state.set_status_component(tgt, sc);
            }

            // More status hooks go here (Burning DoT, armor breaks, etc.)
        }

        if (finalAmount <= 0.0f) {
            return false;
        }

        const int32_t dmgInt = static_cast<int32_t>(std::round(finalAmount));
        if (dmgInt <= 0) {
            return false;
        }

        const bool died = RF::apply_damage(stats, dmgInt);
        state.set_stats(tgt, stats);

        return died;
    }

} // namespace RF::Calcs::Combat
