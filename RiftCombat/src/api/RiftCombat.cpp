// RiftCombat.cpp
#include "pch.h"
#include "../../include/RiftCombat/RiftCombat.hpp"
// Ability impls (paths may need tweaking depending on your solution layout)
#include "src/core/player/riftstep/riftstep.hpp"
#include "src/core/player/solar/L1_Solar_Burst/SolarBurst.hpp"
#include "src/core/basic/BasicAttack.hpp"

// ---- S2C packing (include order matters, same stack you use in RiftSyncServer) ----
#include "src/core/s2c_messages/s2c_messages.hpp"
#include "src/core/serialization/rfh_wire_core.hpp"
#include "include/RiftHandler/rfh_serializer.hpp"
#include "src/core/serialization/server_s2c_pack_shims.hpp"
#include "src/core/serialization/rfh_pack_bridge.hpp"
#include "include/GlobalCalcs/GlobalFunctions.hpp"
#include <cmath>     // std::abs, std::lround, std::sqrt
#include <algorithm> // std::max

namespace RiftCombat {

    using RF::EntityID;
    using RF::Vec3;

    namespace {
        inline EntityID eid_from_u32(uint32_t u) {
            EntityID e{}; e.v = u; return e;
        }

        inline Vec3 norm_or_zero(Vec3 v) {
            const float len2 = v.x * v.x + v.y * v.y + v.z * v.z;
            if (len2 < 1e-12f) return { 0.f, 0.f, 0.f };
            const float inv = 1.0f / std::sqrt(len2);
            return { v.x * inv, v.y * inv, v.z * inv };
        }

        inline int32_t quantize_pos(float v) {
            return static_cast<int32_t>(std::lround(v));
        }
    } // anonymous

    // -------------------------------------------------------------------------
    // Module ctor
    // -------------------------------------------------------------------------
    Module::Module(RF::RiftState& state,
        RF::PhysicsWorld& phys,
        NetBus& bus,
        RiftAbilities::Hooks hooks)
        : state_(state)
        , phys_(phys)
        , bus_(bus)
        , hooks_(std::move(hooks))
    {
    }

    // -------------------------------------------------------------------------
    // Riftstep input pipeline
    // -------------------------------------------------------------------------
    void Module::on_rift_dir_intent(uint32_t conn, const Vec3& dir) {
        pending_[conn].dir = norm_or_zero(dir);
    }

    void Module::on_rift_activate(uint32_t conn) {
        EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) {
            return; // no bound player
        }

        Vec3 dir{ 0.f, 0.f, 0.f };
        if (auto it = pending_.find(conn); it != pending_.end()) {
            dir = it->second.dir;
        }

        do_riftstep(conn, eid, dir);
    }

    void Module::do_riftstep(uint32_t conn, EntityID eid, const Vec3& dirIn) {
        using namespace RiftAbilities::Player::Riftstep;

        RF::Transform t{};
        if (!state_.get_transform(eid, t)) {
            return;
        }

        Vec3 dir = dirIn;
        if (std::abs(dir.x) + std::abs(dir.y) + std::abs(dir.z) < 1e-6f) {
            // Z-up forward from yaw if no dir provided
            dir.x = std::sin(t.yaw);
            dir.y = std::cos(t.yaw);
            dir.z = 0.f;
        }

        ExecuteContext ctx{
            state_,
            phys_,
            eid,
            dir,
            /*maxRange*/ 6.0f,
            /*radius*/   0.45f,
            /*height*/   1.0f,
            /*allowedPen*/ 0.02f
        };

        auto R = Execute(ctx); // comes from RiftAbilities::Player::Riftstep

        // Emit S2C_RiftStepInitiated (matches s2c_messages.hpp + server_s2c_pack_shims.hpp)
        ::RiftHandler::S2C::S2C_RiftStep out{};
        out.server_tick = 0;  // TODO: wire real tick when you have it
        out.instigator_entity_id = static_cast<uint32_t>(eid.v);

        out.actual_start_position = {
            quantize_pos(R.from.x),
            quantize_pos(R.from.y),
            quantize_pos(R.from.z)
        };
        out.calculated_target_position = {
            quantize_pos(R.to.x),
            quantize_pos(R.to.y),
            quantize_pos(R.to.z)
        };
        out.actual_final_position = {
            quantize_pos(R.final.x),
            quantize_pos(R.final.y),
            quantize_pos(R.final.z)
        };

        // Cosmetics for client
        out.cosmetic_travel_ms = static_cast<uint16_t>(180); // 0.18s

        // vfx string IDs became tags; 0 = none for now.
        out.vfx_start_tag = 0;
        out.vfx_travel_tag = 0;
        out.vfx_end_tag = 0;

        std::vector<std::uint8_t> bytes;
        ::RiftHandler::Pack(bytes, out);
        bus_.send_to(conn, bytes);
    }

    // -------------------------------------------------------------------------
    // Solar Burst
    // -------------------------------------------------------------------------
    void Module::on_solar_burst(uint32_t conn) {
        EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) {
            // Emit a basic failure for now
            ::RiftHandler::S2C::S2C_ActionFailed fail{};
            fail.server_tick = 0;  // TODO: real tick
            fail.client_seq = 0;  // TODO: your tracked client action seq (if any)
            fail.kind = ::RiftHandler::S2C::ActionKind::Ability;
            fail.action_id = 0;  // TODO: canonical SolarBurst ID
            fail.reason = ::RiftHandler::S2C::FailReason::INVALID_TARGET;

            std::vector<std::uint8_t> bytes;
            ::RiftHandler::Pack(bytes, fail);
            bus_.send_to(conn, bytes);
            return;
        }

        using namespace RiftAbilities::Player::Solar;

        SolarBurst::ExecuteContext ctx{
            state_,
            phys_,
            eid,
            /*radius*/        3.0f,
            /*knockbackSpeed*/6.0f,
            /*selfImmunity*/  true
        };

        (void)SolarBurst::Execute(ctx);
        // Visuals currently rely on snapshots; add a dedicated S2C later if you want explicit VFX sync.
    }

    // -------------------------------------------------------------------------
    // Player basic attack
    // -------------------------------------------------------------------------
    void Module::on_basic_attack(uint32_t conn) {
        EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) {
            return;
        }

        RF::Transform t{};
        if (!state_.get_transform(eid, t)) {
            return;
        }

        Vec3 fwd{ std::sin(t.yaw), std::cos(t.yaw), 0.0f };
        Vec3 origin{ t.px, t.py, t.pz + 0.9f };

        using namespace RiftAbilities::Player::Combat::BasicAttack;

        ExecuteContext ctx{
            state_,
            phys_,
            eid,
            origin,
            fwd,
            /*range*/   3.0f,
            /*damage*/  10.0f,
            /*impulse*/ 3.0f,
            /*ignoreSelf*/ true
        };

        auto r = Execute(ctx);

#if 1 /* COMBAT_DEBUG */
        std::cout << "[basic] " << (r.hit ? "hit" : "miss")
            << " inst=" << eid.v
            << " tgt=" << r.target_eid << "\n";
#endif

        if (r.hit && r.target_eid) {
            state_.apply_damage(
                eid_from_u32(r.target_eid),
                eid,
                static_cast<int>(std::lround(ctx.damage))
            );
#if 1 /* COMBAT_DEBUG */
            std::cout << "[basic] applied dmg to tgt=" << r.target_eid << "\n";
#endif
            return;
        }

        // ---- Fallback cone if the physics ray/sweep missed (tile worlds etc.) ----
        const float range = ctx.range;
        const float cosHalfAngle = std::cos(0.7f); // ~80°
        Vec3 dirN = fwd; // already unit in XY

        EntityID best{};
        float bestD2 = range * range;

        state_.for_each_entity([&](EntityID cand) {
            if (cand.v == eid.v) return;
            if (!state_.is_alive(cand)) return;

            RF::Transform ct{};
            if (!state_.get_transform(cand, ct)) return;

            const float dx = ct.px - origin.x;
            const float dy = ct.py - origin.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > bestD2) return;

            const float invd = 1.f / std::max(std::sqrt(d2), 1e-6f);
            const float dot = (dx * dirN.x + dy * dirN.y) * invd;
            if (dot < cosHalfAngle) return;

            best = cand;
            bestD2 = d2;
            });

        if (best.v) {
            state_.apply_damage(best, eid, static_cast<int>(std::lround(ctx.damage)));
#if 1 /* COMBAT_DEBUG */
            std::cout << "[basic/fb] cone hit inst=" << eid.v
                << " tgt=" << best.v << "\n";
#endif
        }
    }

    // -------------------------------------------------------------------------
    // NPC helpers
    // -------------------------------------------------------------------------
    void Module::npc_melee_swing(EntityID npc, float range, int dmg) {
        RF::Transform t{};
        if (!state_.get_transform(npc, t)) return;

        Vec3 origin{ t.px, t.py, t.pz + 0.9f };
        Vec3 fwd{ std::sin(t.yaw), std::cos(t.yaw), 0.0f };

        using namespace RiftAbilities::Player::Combat::BasicAttack;

        ExecuteContext ctx{
            state_,
            phys_,
            npc,
            origin,
            fwd,
            range,
            static_cast<float>(dmg),
            /*impulse*/ 0.0f,
            /*ignoreSelf*/ true
        };

        auto r = Execute(ctx);
        if (r.hit && r.target_eid) {
            state_.apply_damage(eid_from_u32(r.target_eid), npc, dmg);
            return;
        }

        // Same cone fallback as player basic
        const float cosHalf = std::cos(0.7f);
        EntityID best{};
        float bestD2 = range * range;

        state_.for_each_entity([&](EntityID cand) {
            if (cand.v == npc.v || !state_.is_alive(cand)) return;

            RF::Transform ct{};
            if (!state_.get_transform(cand, ct)) return;

            const float dx = ct.px - origin.x;
            const float dy = ct.py - origin.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > bestD2) return;

            const float invd = 1.f / std::max(std::sqrt(d2), 1e-6f);
            const float dot = (dx * fwd.x + dy * fwd.y) * invd;
            if (dot < cosHalf) return;

            best = cand;
            bestD2 = d2;
            });

        if (best.v) {
            state_.apply_damage(best, npc, dmg);
        }
    }

    void Module::npc_hitscan(EntityID npc, Vec3 target, float range, int dmg) {
        RF::Transform t{};
        if (!state_.get_transform(npc, t)) return;

        Vec3 origin{ t.px, t.py, t.pz + 0.6f };
        Vec3 dir{
            target.x - origin.x,
            target.y - origin.y,
            target.z - origin.z
        };

        const float l2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
        if (l2 < 1e-6f) return;
        const float inv = 1.f / std::sqrt(l2);
        dir.x *= inv; dir.y *= inv; dir.z *= inv;

        using namespace RiftAbilities::Player::Combat::BasicAttack;

        ExecuteContext ctx{
            state_,
            phys_,
            npc,
            origin,
            dir,
            range,
            static_cast<float>(dmg),
            /*impulse*/ 2.0f,
            /*ignoreSelf*/ true
        };

        auto r = Execute(ctx);
        if (r.hit && r.target_eid) {
            state_.apply_damage(eid_from_u32(r.target_eid), npc, dmg);
            return;
        }

        // Tiny AoE catch near intended target (e.g. 1.2 m)
        EntityID best{};
        float bestD2 = 1.2f * 1.2f;

        state_.for_each_entity([&](EntityID cand) {
            if (cand.v == npc.v || !state_.is_alive(cand)) return;

            RF::Transform ct{};
            if (!state_.get_transform(cand, ct)) return;

            const float dx = ct.px - target.x;
            const float dy = ct.py - target.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > bestD2) return;

            best = cand;
            bestD2 = d2;
            });

        if (best.v) {
            state_.apply_damage(best, npc, dmg);
        }
    }

    void Module::npc_fire_bow(EntityID npc, Vec3 target, float range, int dmg) {
        RF::Transform t{};
        if (!state_.get_transform(npc, t)) return;

        Vec3 origin{ t.px, t.py, t.pz + 1.2f };
        Vec3 dir{
            target.x - origin.x,
            target.y - origin.y,
            target.z - origin.z
        };

        const float l2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
        if (l2 < 1e-6f) return;
        const float inv = 1.f / std::sqrt(l2);
        dir.x *= inv; dir.y *= inv; dir.z *= inv;

        using namespace RiftAbilities::Player::Combat::BasicAttack;

        ExecuteContext ctx{
            state_,
            phys_,
            npc,
            origin,
            dir,
            range,
            static_cast<float>(dmg),
            /*impulse*/ 5.0f,
            /*ignoreSelf*/ true
        };

        auto r = Execute(ctx);
        if (r.hit && r.target_eid) {
            state_.apply_damage(eid_from_u32(r.target_eid), npc, dmg);
            return;
        }

        // Tiny AoE catch near intended target (e.g. 1.2 m)
        EntityID best{};
        float bestD2 = 1.2f * 1.2f;

        state_.for_each_entity([&](EntityID cand) {
            if (cand.v == npc.v || !state_.is_alive(cand)) return;

            RF::Transform ct{};
            if (!state_.get_transform(cand, ct)) return;

            const float dx = ct.px - target.x;
            const float dy = ct.py - target.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > bestD2) return;

            best = cand;
            bestD2 = d2;
            });

        if (best.v) {
            state_.apply_damage(best, npc, dmg);
        }
    }

} // namespace RiftCombat
