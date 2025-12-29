// File: RiftHandler/include/net/serialization/client_c2s_pack_shims.hpp
#pragma once

#include <vector>
#include <cstdint>
#include <string>
#include <algorithm>
#include <type_traits>

#include "include/c2s_messages/c2s_messages.hpp"
#include "include/net/rfh_wire_pack.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"

namespace RiftHandler::Wire {

    // These must stay aligned with the server C2S unpack shims.
    template<> struct ToKind<::RiftHandler::C2S::C2S_MovementInputMsg> { static constexpr Kind value = Kind::C2S_MovementInput; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_TurnIntentMsg> { static constexpr Kind value = Kind::C2S_TurnIntent; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_RiftStepActivationMsg> { static constexpr Kind value = Kind::C2S_RiftStepActivation; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_BasicAttackIntentMsg> { static constexpr Kind value = Kind::C2S_BasicAttackIntent; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_UseAbilityMsg> { static constexpr Kind value = Kind::C2S_UseAbility; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_InteractMsg> { static constexpr Kind value = Kind::C2S_UseInteract; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_PingMsg> { static constexpr Kind value = Kind::C2S_Ping; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_JoinRequestMsg> { static constexpr Kind value = Kind::C2S_JoinRequest; };

    template<> struct ToKind<::RiftHandler::C2S::C2S_RequestInventory> { static constexpr Kind value = Kind::C2S_RequestInventory; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_SwapActiveSet> { static constexpr Kind value = Kind::C2S_SwapActiveSet; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_QuitMsg> { static constexpr Kind value = Kind::C2S_QuitMsg; };

    template<> struct ToKind<::RiftHandler::C2S::C2S_LoginCredentialsMsg> { static constexpr Kind value = Kind::C2S_LoginCredentials; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_RedeemKeyMsg> { static constexpr Kind value = Kind::C2S_RedeemKey; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_SessionResumeMsg> { static constexpr Kind value = Kind::C2S_SessionResume; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_ChatSendMsg> { static constexpr Kind value = Kind::C2S_ChatSend; };

    template<> struct ToKind<::RiftHandler::C2S::C2S_MoveGridMsg> { static constexpr Kind value = Kind::C2S_MoveGrid; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_EquipArmorMsg> { static constexpr Kind value = Kind::C2S_EquipArmor; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_UnequipArmorMsg> { static constexpr Kind value = Kind::C2S_UnequipArmor; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_EquipWeaponMsg> { static constexpr Kind value = Kind::C2S_EquipWeapon; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_UnequipWeaponMsg> { static constexpr Kind value = Kind::C2S_UnequipWeapon; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_ResizeGridMsg> { static constexpr Kind value = Kind::C2S_ResizeGrid; };
    template<> struct ToKind<::RiftHandler::C2S::C2S_SetActiveSetMsg> { static constexpr Kind value = Kind::C2S_SetActiveSet; };

} // namespace RiftHandler::Wire

namespace RiftHandler::C2S {

    static_assert(std::is_same_v<std::underlying_type_t<C2S_RiftStepDirectionalIntent>, std::uint8_t>,
        "Wire expects C2S_RiftStepDirectionalIntent to be u8.");

    static_assert(std::is_same_v<std::underlying_type_t<Shared::ChatChannel>, std::uint8_t>,
        "Wire expects Shared::ChatChannel to be u8.");

    static_assert(sizeof(Shared::SessionGuid16) == 16,
        "Wire expects SessionGuid16 to be exactly 16 bytes.");

    // If your protocol design expects these fixed widths (your comments imply it does):
    static_assert(sizeof(EntityID) == 4, "Wire expects EntityId to be exactly 32-bit.");
    static_assert(sizeof(AbilityID) == 4, "Wire expects AbilityId to be 32-bit.");
    // -------------------------------------------------------------------------
    // Limits (must match server_c2s_unpack_shims.hpp)
    // -------------------------------------------------------------------------
    static constexpr std::size_t kMaxEmailChars = 256;
    static constexpr std::size_t kMaxPasswordChars = 512;
    static constexpr std::size_t kMaxChannelChars = 64;
    static constexpr std::size_t kMaxPlatformChars = 64;
    static constexpr std::size_t kMaxClientVersionChars = 64;
    static constexpr std::size_t kMaxRedeemCodeChars = 64;
    static constexpr std::size_t kMaxChatTextChars = 256;
    static constexpr std::size_t kMaxTargetNameChars = 64;

    static inline void PackStringBounded(std::vector<uint8_t>& out, const std::string& s, size_t maxChars)
    {
        using ::RiftHandler::Wire::PackStringLE;
        if (s.size() <= maxChars) { PackStringLE(out, s); return; }
        PackStringLE(out, std::string(s.data(), s.data() + maxChars));
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_MovementInputMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.input_sequence);
        PackVec3LE(out, m.local_direction_intent);
        PackVec3LE(out, m.aim_direction);

        // These are uint8_t on-wire.
        PackScalarLE(out, m.is_sprinting);
        PackScalarLE(out, m.is_jumping);
        PackScalarLE(out, m.is_crouching);
        PackScalarLE(out, m.stance);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_TurnIntentMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.turn_delta_degrees);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_RiftStepActivationMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackEnumLE(out, m.directional_intent); // u8
        PackScalarLE(out, m.flags);            // u16
        if (m.flags & C2S_RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
            PackVec3LE(out, m.client_hint_target);
        }
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_BasicAttackIntentMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackVec3LE(out, m.aim_direction);
        PackScalarLE(out, m.source_entity_id);
        PackScalarLE(out, m.target_entity_id);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_UseAbilityMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.ability_id);
        PackScalarLE(out, m.target_entity_id);
        PackVec3LE(out, m.target_position);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_InteractMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackVec3LE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.target_entity_id);
        PackVec3LE(out, m.target_position);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_PingMsg& m)
    {
        ::RiftHandler::Wire::PackScalarLE(out, m.client_timestamp_ms);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_JoinRequestMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;

        PackScalarLE(out, m.client_timestamp_ms);

        // Fixed-size payload (no length prefixes). Must match server unpack.
        out.insert(out.end(),
            m.character_id_to_load.data(),
            m.character_id_to_load.data() + m.character_id_to_load.size());

        out.insert(out.end(),
            m.username.data(),
            m.username.data() + m.username.size());
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_RequestInventory& m)
    {
        ::RiftHandler::Wire::PackScalarLE(out, m.client_timestamp_ms);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_SwapActiveSet& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.client_timestamp_ms);
        PackScalarLE(out, m.loadout_index);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_QuitMsg& m)
    {
        ::RiftHandler::Wire::PackScalarLE(out, m.client_timestamp_ms);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_LoginCredentialsMsg& m)
    {
        PackStringBounded(out, m.email, kMaxEmailChars);
        PackStringBounded(out, m.password, kMaxPasswordChars);
        PackStringBounded(out, m.channel, kMaxChannelChars);
        PackStringBounded(out, m.platform, kMaxPlatformChars);
        PackStringBounded(out, m.clientVersion, kMaxClientVersionChars);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_RedeemKeyMsg& m)
    {
        PackStringBounded(out, m.code, kMaxRedeemCodeChars);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_SessionResumeMsg& m)
    {
        // Fixed-size GUID bytes (no length prefix).
        out.insert(out.end(), m.sessionGuid.begin(), m.sessionGuid.end());

        PackStringBounded(out, m.channel, kMaxChannelChars);
        PackStringBounded(out, m.clientVersion, kMaxClientVersionChars);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_ChatSendMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;

        PackScalarLE(out, m.client_timestamp_ms);
        PackEnumLE(out, m.channel); // u8 underlying expected
        PackStringBounded(out, m.text, kMaxChatTextChars);
        PackStringBounded(out, m.targetName, kMaxTargetNameChars);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_MoveGridMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.from);
        PackScalarLE(out, m.to);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_EquipArmorMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.slot);
        PackScalarLE(out, m.playerLevel);
        PackScalarLE(out, m.iid);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_UnequipArmorMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.slot);
        PackScalarLE(out, m.toGridHasValue);
        PackScalarLE(out, m.toGrid);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_EquipWeaponMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout);
        PackScalarLE(out, m.set);
        PackScalarLE(out, m.hand);
        PackScalarLE(out, m.playerLevel);
        PackScalarLE(out, m.iid);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_UnequipWeaponMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout);
        PackScalarLE(out, m.set);
        PackScalarLE(out, m.hand);
        PackScalarLE(out, m.toGridHasValue);
        PackScalarLE(out, m.toGrid);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_ResizeGridMsg& m)
    {
        ::RiftHandler::Wire::PackScalarLE(out, m.newCap);
    }

    inline void PackBody(std::vector<uint8_t>& out, const C2S_SetActiveSetMsg& m)
    {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.loadout);
        PackScalarLE(out, m.set);
    }

} // namespace RiftHandler::C2S
