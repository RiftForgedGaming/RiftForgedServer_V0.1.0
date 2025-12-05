#pragma once
#include <vector>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include "include/RiftShared/Ids.hpp"
#include "../c2s_messages/c2s_messages.hpp"
#include "rfh_wire_core.hpp"
#include "rfh_wire_endian_and_serializers.hpp"

// Only ToKind + FREE PackBody live here.

namespace RiftHandler::Wire {
    template<class Msg> struct ToKind;

    // ---- C2S kind mapping ----
    template<> struct ToKind<::RiftHandler::C2S::JoinRequestMsg> { static constexpr Kind value = Kind::C2S_JoinRequest; };
    template<> struct ToKind<::RiftHandler::C2S::PingMsg> { static constexpr Kind value = Kind::C2S_Ping; };
    template<> struct ToKind<::RiftHandler::C2S::MovementInputMsg> { static constexpr Kind value = Kind::C2S_MovementInput; };
    template<> struct ToKind<::RiftHandler::C2S::TurnIntentMsg> { static constexpr Kind value = Kind::C2S_TurnIntent; };
    template<> struct ToKind<::RiftHandler::C2S::RiftStepActivationMsg> { static constexpr Kind value = Kind::C2S_RiftStepActivation; };
    template<> struct ToKind<::RiftHandler::C2S::BasicAttackIntentMsg> { static constexpr Kind value = Kind::C2S_BasicAttackIntent; };
    template<> struct ToKind<::RiftHandler::C2S::UseAbilityMsg> { static constexpr Kind value = Kind::C2S_UseAbility; };
    template<> struct ToKind<::RiftHandler::C2S::InteractMsg> { static constexpr Kind value = Kind::C2S_UseInteract; };
    template<> struct ToKind<::RiftHandler::C2S::RequestInventory> { static constexpr Kind value = Kind::C2S_RequestInventory; };
    template<> struct ToKind<::RiftHandler::C2S::SwapActiveSet> { static constexpr Kind value = Kind::C2S_SwapActiveSet; };
    template<> struct ToKind<::RiftHandler::C2S::QuitMsg> { static constexpr Kind value = Kind::C2S_QuitMsg; };
    template<> struct ToKind<::RiftHandler::C2S::LoginCredentialsMsg> { static constexpr Kind value = Kind::C2S_LoginCredentials; };
    template<> struct ToKind<::RiftHandler::C2S::SessionResumeMsg> { static constexpr Kind value = Kind::C2S_SessionResume; };
    template<> struct ToKind<::RiftHandler::C2S::RedeemKeyMsg> { static constexpr Kind value = Kind::C2S_RedeemKey; };
    template<> struct ToKind<::RiftHandler::C2S::ChatSendMsg> { static constexpr Kind value = Kind::C2S_ChatSend; };
    template<> struct ToKind<::RiftHandler::C2S::MoveGridMsg> { static constexpr Kind value = Kind::C2S_MoveGrid; };
    template<> struct ToKind<::RiftHandler::C2S::EquipArmorMsg> { static constexpr Kind value = Kind::C2S_EquipArmor; };
    template<> struct ToKind<::RiftHandler::C2S::UnequipArmorMsg> { static constexpr Kind value = Kind::C2S_UnequipArmor; };
    template<> struct ToKind<::RiftHandler::C2S::EquipWeaponMsg> { static constexpr Kind value = Kind::C2S_EquipWeapon; };
    template<> struct ToKind<::RiftHandler::C2S::UnequipWeaponMsg> { static constexpr Kind value = Kind::C2S_UnequipWeapon; };
    template<> struct ToKind<::RiftHandler::C2S::ResizeGridMsg> { static constexpr Kind value = Kind::C2S_ResizeGrid; };
    template<> struct ToKind<::RiftHandler::C2S::SetActiveSetMsg> { static constexpr Kind value = Kind::C2S_SetActiveSet; };

} // namespace RiftHandler::Wire


namespace RiftHandler::C2S {

    // ---- single, shared helper: define ONCE and above all uses ----
    static inline void PackStr16(std::vector<uint8_t>& out, const std::string& s) {
        using ::RiftHandler::Wire::PackScalarLE;
        const auto n = static_cast<uint16_t>(std::min<size_t>(s.size(), 0xFFFF));
        PackScalarLE(out, n);
        out.insert(out.end(), s.data(), s.data() + n);
    }

    // JoinRequest — ts (u64), raw 36B id, raw 32B username
    inline void PackBody(std::vector<uint8_t>& out, const JoinRequestMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        out.insert(out.end(), m.character_id_to_load, m.character_id_to_load + 36);
        out.insert(out.end(), m.username, m.username + 32);
    }

    // Ping — ts (u64)
    inline void PackBody(std::vector<uint8_t>& out, const PingMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
    }

    // MovementInput
    inline void PackBody(std::vector<uint8_t>& out, const MovementInputMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.input_sequence);
        PackVec3LE(out, m.local_direction_intent);
        PackVec3LE(out, m.aim_direction);

        PackScalarLE(out, static_cast<uint8_t>(m.is_sprinting ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_jumping ? 1 : 0));
        PackScalarLE(out, static_cast<uint8_t>(m.is_crouching ? 1 : 0));

        PackScalarLE(out, m.stance);
    }

    // TurnIntent — ts (u64), delta (f32)
    inline void PackBody(std::vector<uint8_t>& out, const TurnIntentMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.turn_delta_degrees);
    }

    // RiftStepActivation — ts (u64), intent (enum), flags (u32), [optional Vec3]
    inline void PackBody(std::vector<uint8_t>& out, const RiftStepActivationMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackEnumLE(out, m.directional_intent);
        PackScalarLE(out, m.flags);
        if (m.flags & RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
            PackVec3LE(out, m.client_hint_target);
        }
    }

    // BasicAttackIntent — ts, aim, srcEID, tgtEID
    inline void PackBody(std::vector<uint8_t>& out, const BasicAttackIntentMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackVec3LE(out, m.aim_direction);
        PackScalarLE(out, m.source_entity_id);
        PackScalarLE(out, m.target_entity_id);
    }

    // UseAbility — ts, ability_id(native), target_eid, target_pos
    inline void PackBody(std::vector<uint8_t>& out, const UseAbilityMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;
        PackScalarLE(out, m.client_timestamp_ms);
        if constexpr (sizeof(m.ability_id) == 2) PackScalarLE(out, static_cast<uint16_t>(m.ability_id));
        else                                      PackScalarLE(out, static_cast<uint32_t>(m.ability_id));
        PackScalarLE(out, m.target_entity_id);
        PackVec3LE(out, m.target_position);
    }

    // Interact — empty
    inline void PackBody(std::vector<uint8_t>&, const InteractMsg&) {}

    // RequestInventory — ts
    inline void PackBody(std::vector<uint8_t>& out, const RequestInventory& m) {
        ::RiftHandler::Wire::PackScalarLE(out, m.client_timestamp_ms);
    }

    // SwapActiveSet — ts, loadout_index (u8)
    inline void PackBody(std::vector<uint8_t>& out, const SwapActiveSet& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.loadout_index);
    }

    // QuitMsg — ts
    inline void PackBody(std::vector<uint8_t>& out, const QuitMsg& m) {
        ::RiftHandler::Wire::PackScalarLE(out, m.client_timestamp_ms);
    }

    // LoginCredentials: email, password, channel, clientVersion
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::C2S::LoginCredentialsMsg& m) {
        PackStr16(out, m.email);
        PackStr16(out, m.password);
        PackStr16(out, m.channel);
        PackStr16(out, m.clientVersion);
    }

    // SessionResume: sessionGuid[16], channel, clientVersion
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::C2S::SessionResumeMsg& m) {
        out.insert(out.end(), m.sessionGuid, m.sessionGuid + 16);
        PackStr16(out, m.channel);
        PackStr16(out, m.clientVersion);
    }

    // RedeemKey: code
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::C2S::RedeemKeyMsg& m) {
        PackStr16(out, m.code);
    }

    // ChatSend: ts, channel(u8), text(str16), targetName(str16)
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::C2S::ChatSendMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;

        const size_t kMaxText = 256;
        const size_t kMaxName = 64;
        const std::string text = (m.text.size() > kMaxText) ? m.text.substr(0, kMaxText) : m.text;
        const std::string tgt = (m.targetName.size() > kMaxName) ? m.targetName.substr(0, kMaxName) : m.targetName;

        PackScalarLE(out, m.client_timestamp_ms);
        PackEnumLE(out, m.channel);
        PackStr16(out, text);
        PackStr16(out, tgt);
    }
    // MoveGrid
    inline void PackBody(std::vector<uint8_t>& out, const MoveGridMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.from);   // u32
        PackScalarLE(out, m.to);     // i32
    }

    // EquipArmor
    inline void PackBody(std::vector<uint8_t>& out, const EquipArmorMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.slot);         // u8
        PackScalarLE(out, m.playerLevel);  // u16
        PackScalarLE(out, m.iid);          // u64
    }

    // UnequipArmor
    inline void PackBody(std::vector<uint8_t>& out, const UnequipArmorMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.slot);           // u8
        PackScalarLE(out, m.toGridHasValue); // u8
        PackScalarLE(out, m.toGrid);         // u32
    }

    // EquipWeapon
    inline void PackBody(std::vector<uint8_t>& out, const EquipWeaponMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout);      // u8
        PackScalarLE(out, m.set);          // u8
        PackScalarLE(out, m.hand);         // u8
        PackScalarLE(out, m.playerLevel);  // u16
        PackScalarLE(out, m.iid);          // u64
    }

    // UnequipWeapon
    inline void PackBody(std::vector<uint8_t>& out, const UnequipWeaponMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout);        // u8
        PackScalarLE(out, m.set);            // u8
        PackScalarLE(out, m.hand);           // u8
        PackScalarLE(out, m.toGridHasValue); // u8
        PackScalarLE(out, m.toGrid);         // u32
    }

    // ResizeGrid
    inline void PackBody(std::vector<uint8_t>& out, const ResizeGridMsg& m) {
        ::RiftHandler::Wire::PackScalarLE(out, m.newCap); // u8
    }

    // SetActiveSet
    inline void PackBody(std::vector<uint8_t>& out, const SetActiveSetMsg& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout); // u8
        PackScalarLE(out, m.set);     // u8
    }

} // namespace RiftHandler::C2S
