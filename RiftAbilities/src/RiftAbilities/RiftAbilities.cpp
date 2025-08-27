#include "pch.h"
#include "../../include/RiftAbilities/RiftAbilities.hpp"

// Ability impls
#include "../core/player/riftstep/riftstep.hpp"
#include "../core/player/solar/L1_Solar_Burst/SolarBurst.hpp"

// ---- S2C packing (include order matters) ----
#include "src/core/s2c_messages/s2c_messages.hpp"
#include "src/core/serialization/rfh_wire_core.hpp"
#include "include/RiftHandler/rfh_serializer.hpp"
#include "src/core/serialization/server_s2c_pack_shims.hpp"
#include "src/core/serialization/rfh_pack_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits> // for static_assert

namespace RiftAbilities {

    // Make sure we're seeing the right struct (enum in the 3rd field)
    static_assert(std::is_same_v<
        decltype(RiftHandler::S2C::S2C_AbilityFailedMsg{}.reason),
        RiftHandler::S2C::AbilityFailureReason > ,
        "AbilityFailedMsg.reason type mismatch (check includes/versions)");

    // ---------- helpers ----------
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
            // Z-up: forward from yaw
            dir.x = std::sin(t.yaw);
            dir.y = std::cos(t.yaw);
            dir.z = 0.f;
        }

        ExecuteContext ctx{
            state_, phys_, eid, dir,
            /*maxRange*/ 6.0f, /*radius*/ 0.45f, /*height*/ 1.0f, /*allowedPen*/ 0.02f
        };
        auto R = Execute(ctx);

        ::RiftHandler::S2C::S2C_RiftStepInitiatedMsg out{};
        out.instigator_entity_id = eid.v;
        out.actual_start_position = { R.from.x,  R.from.y,  R.from.z };
        out.calculated_target_position = { R.to.x,    R.to.y,    R.to.z };
        out.actual_final_position = { R.final.x, R.final.y, R.final.z };
        out.cosmetic_travel_duration_sec = 0.18f;
        out.start_vfx_id = "rift_start";
        out.travel_vfx_id = "rift_travel";
        out.end_vfx_id = "rift_end";
        out.entry_effect_ids = {};
        out.exit_effect_ids = {};

        std::vector<uint8_t> bytes;
        ::RiftHandler::Pack(bytes, out);
        bus_.send_to(conn, bytes);
    }

    // ---------- Solar Burst ----------
    void Module::on_solar_burst(uint32_t conn) {
        RF::EntityID eid{};
        if (!bus_.conn_to_player(conn, eid)) {
            // Could not resolve player for this connection → fail fast so UI can beep.
            ::RiftHandler::S2C::S2C_AbilityFailedMsg fail{};
            fail.player_id = std::nullopt; // unknown here
            fail.ability_id = 0u;           // TODO(brinn): wire your AbilityIds here
            fail.reason = ::RiftHandler::S2C::AbilityFailureReason::INVALID_TARGET;
            fail.instigator_entity_id = 0u;
            fail.source_entity_id = 0u;

            std::vector<uint8_t> bytes;
            ::RiftHandler::Pack(bytes, fail);
            bus_.send_to(conn, bytes);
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
        // Success path currently relies on snapshots for visual state change.
        // Add an S2C "SolarBurstTriggered" later if you want guaranteed client VFX.
    }
} // namespace RiftAbilities
