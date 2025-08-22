#pragma once
#include <vector>
#include "../s2c_messages/s2c_messages.hpp"
#include "rfh_wire_endian_and_serializers.hpp"
#include "rfh_wire_core.hpp"

// Forward declare the primary so specializations below are valid
namespace RiftHandler::Wire {
    template<class Msg> struct ToKind;
}
// Only ToKind + FREE PackBody here. Do NOT define Wire::Pack in this file.

namespace RiftHandler::Wire {
    template<> struct ToKind<::RiftHandler::S2C::S2C_PongMsg> { static constexpr Kind value = Kind::S2C_Pong; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_JoinSuccessMsg> { static constexpr Kind value = Kind::S2C_JoinSuccess; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_BasicAttackFailedMsg> { static constexpr Kind value = Kind::S2C_BasicAttackFailed; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_AbilityFailedMsg> { static constexpr Kind value = Kind::S2C_AbilityFailed; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_RiftStepInitiatedMsg> { static constexpr Kind value = Kind::S2C_RiftStepInitiated; };
} // namespace RiftHandler::Wire

namespace RiftHandler::S2C {

    namespace detail {
        template <class Msg>
        constexpr uint32_t get_instigator_like_id(const Msg& m) {
            if constexpr (requires { m.source_entity_id; })        return static_cast<uint32_t>(m.source_entity_id);
            else if constexpr (requires { m.instigator_entity_id; })return static_cast<uint32_t>(m.instigator_entity_id);
            else if constexpr (requires { m.attacker_entity_id; })  return static_cast<uint32_t>(m.attacker_entity_id);
            else if constexpr (requires { m.actor_entity_id; })     return static_cast<uint32_t>(m.actor_entity_id);
            else if constexpr (requires { m.entity_id; })           return static_cast<uint32_t>(m.entity_id);
            else if constexpr (requires { m.owner_entity_id; })     return static_cast<uint32_t>(m.owner_entity_id);
            else return 0u;
        }
        template <class Msg>
        constexpr auto get_ability_like_id(const Msg& m) {
            if constexpr (requires { m.ability_id; })        return m.ability_id;
            else if constexpr (requires { m.skill_id; })     return m.skill_id;
            else if constexpr (requires { m.spell_id; })     return m.spell_id;
            else if constexpr (requires { m.ability; })      return m.ability;
            else if constexpr (requires { m.ability_index; })return m.ability_index;
            else return static_cast<uint32_t>(0);
        }
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_PongMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.server_timestamp_ms);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_JoinSuccessMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackStringLE;
        PackScalarLE(out, m.assigned_player_id);
        PackScalarLE(out, m.server_tick_rate_hz);
        PackStringLE(out, m.welcome_message);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_BasicAttackFailedMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        PackScalarLE(out, detail::get_instigator_like_id(m));
        PackEnumLE(out, m.reason);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_AbilityFailedMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        PackScalarLE(out, detail::get_instigator_like_id(m));
        PackScalarLE(out, detail::get_ability_like_id(m));
        PackEnumLE(out, m.reason);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_RiftStepInitiatedMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;
        using ::RiftHandler::Wire::PackStringLE;
        PackScalarLE(out, static_cast<uint32_t>(m.instigator_entity_id));
        PackVec3LE(out, m.actual_start_position);
        PackVec3LE(out, m.calculated_target_position);
        PackVec3LE(out, m.actual_final_position);
        PackScalarLE(out, m.cosmetic_travel_duration_sec);
        PackStringLE(out, m.start_vfx_id);
        PackStringLE(out, m.travel_vfx_id);
        PackStringLE(out, m.end_vfx_id);
        PackScalarLE(out, static_cast<uint32_t>(m.entry_effect_ids.size()));
        for (uint32_t id : m.entry_effect_ids) PackScalarLE(out, id);
        PackScalarLE(out, static_cast<uint32_t>(m.exit_effect_ids.size()));
        for (uint32_t id : m.exit_effect_ids)  PackScalarLE(out, id);
    }

} // namespace RiftHandler::S2C
