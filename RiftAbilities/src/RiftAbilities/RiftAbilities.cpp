#include "pch.h"
#include "../../include/RiftAbilities/RiftAbilities.hpp"

// Ability impls
#include "../core/player/riftstep/riftstep.hpp"
#include "../core/player/solar/L1_Solar_Burst/SolarBurst.hpp"
#include "../core/basic/BasicAttack.hpp"

// ---- S2C packing (include order matters) ----
#include "src/core/s2c_messages/s2c_messages.hpp"
#include "src/core/serialization/rfh_wire_core.hpp"
#include "include/RiftHandler/rfh_serializer.hpp"
#include "src/core/serialization/server_s2c_pack_shims.hpp"
#include "src/core/serialization/rfh_pack_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace RiftAbilities {

    static inline ::RiftHandler::Shared::Vec3 norm_or_zero(::RiftHandler::Shared::Vec3 v) {
        const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len < 1e-6f) return { 0,0,0 };
        const float inv = 1.0f / len;
        return { v.x * inv, v.y * inv, v.z * inv };
    }

    // ---------- Riftstep ----------
    void Module::on_rift_dir_intent(uint32_t conn, const ::RiftHandler::Shared::Vec3& dir) {
        pending_[conn].dir = norm_or_zero(dir);
    }

    void Module::on_rift_activate(uint32_t conn) {
        RF::EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) return;

        ::RiftHandler::Shared::Vec3 dir{ 0,0,0 };
        if (auto it = pending_.find(conn); it != pending_.end()) dir = it->second.dir;

        do_riftstep(conn, eid, dir);
    }

    void Module::do_riftstep(uint32_t conn, RF::EntityID eid, const ::RiftHandler::Shared::Vec3& dirIn) {
        using namespace RiftAbilities::Player::Riftstep;

        RF::Transform t{}; if (!state_.get_transform(eid, t)) return;

        ::RiftHandler::Shared::Vec3 dir = dirIn;
        if (std::abs(dir.x) + std::abs(dir.y) + std::abs(dir.z) < 1e-6f) {
            // Z-up forward from yaw
            dir.x = std::sin(t.yaw);
            dir.y = std::cos(t.yaw);
            dir.z = 0.f;
        }

        ExecuteContext ctx{
            state_, phys_, eid, dir,
            /*maxRange*/ 6.0f, /*radius*/ 0.45f, /*height*/ 1.0f, /*allowedPen*/ 0.02f
        };
        auto R = Execute(ctx);

        // Emit S2C_RiftStepInitiated (matches s2c_messages.hpp + server_s2c_pack_shims.hpp)
        ::RiftHandler::S2C::S2C_RiftStep out{};
        out.server_tick = 0; // TODO: wire real tick
        out.instigator_entity_id = static_cast<uint32_t>(eid.v);

        // Quantize world -> QPos3 (int32). Swap if you have a canonical quantizer.
        auto to_q = [](float v) -> int32_t { return static_cast<int32_t>(std::lround(v)); };

        out.actual_start_position = { to_q(R.from.x),  to_q(R.from.y),  to_q(R.from.z) };
        out.calculated_target_position = { to_q(R.to.x),    to_q(R.to.y),    to_q(R.to.z) };
        out.actual_final_position = { to_q(R.final.x), to_q(R.final.y), to_q(R.final.z) };

        // 0.18s => 180 ms
        out.cosmetic_travel_ms = static_cast<uint16_t>(180);

        // vfx string IDs became tag ints; 0 = none for now.
        out.vfx_start_tag = 0;
        out.vfx_travel_tag = 0;
        out.vfx_end_tag = 0;

        // Effects vectors already default empty.

        std::vector<uint8_t> bytes;
        ::RiftHandler::Pack(bytes, out);  // uses server_s2c_pack_shims / rfh_pack_bridge
        bus_.send_to(conn, bytes);

    }

    // ---------- Solar Burst ----------
    void Module::on_solar_burst(uint32_t conn) {
        RF::EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) {
            ::RiftHandler::S2C::S2C_ActionFailed fail{};
            fail.server_tick = 0;  // TODO: real tick
            fail.client_seq = 0;  // TODO: your tracked client action seq (if any)
            fail.kind = ::RiftHandler::S2C::ActionKind::Ability;
            fail.action_id = 0;  // TODO: your SolarBurst ID
            fail.reason = ::RiftHandler::S2C::FailReason::INVALID_TARGET;

            std::vector<uint8_t> bytes;
            ::RiftHandler::Pack(bytes, fail);  // uses server_s2c_pack_shims / rfh_pack_bridge
            bus_.send_to(conn, bytes);            bus_.send_to(conn, bytes);
            return;
        }

        using namespace RiftAbilities::Player::Solar;
        SolarBurst::ExecuteContext ctx{
            state_, phys_, eid,
            /*radius*/        3.0f,
            /*knockbackSpeed*/6.0f,
            /*selfImmunity*/  true
        };
        (void)SolarBurst::Execute(ctx);
        // Visuals currently rely on snapshots; add a dedicated S2C later if desired.
    }

    // ---------- Basic Attack ----------
    void Module::on_basic_attack(uint32_t conn) {
        RF::EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) return;

        RF::Transform t{}; if (!state_.get_transform(eid, t)) return;

        // Z-up forward from yaw
        ::RiftHandler::Shared::Vec3 fwd{ std::sin(t.yaw), std::cos(t.yaw), 0.0f };
        ::RiftHandler::Shared::Vec3 origin{ t.px, t.py, t.pz + 0.9f };

        using namespace RiftAbilities::Player::Combat::BasicAttack;
        ExecuteContext ctx{
            state_,
            phys_,
            eid,
            origin,
            fwd,
            /*range*/   3.0f,
            /*damage*/ 10.0f,
            /*impulse*/ 3.0f,
            /*ignoreSelf*/ true
        };
        (void)Execute(ctx);
    }

} // namespace RiftAbilities
