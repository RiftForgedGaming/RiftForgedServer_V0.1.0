#pragma once
#include <cstdint>

namespace RiftHandler {

    enum class PacketType : uint8_t {
        Invalid = 0,

        // ========= C2S =========
        C2S_JoinRequest = 1,
        C2S_MovementInput = 2,
        C2S_TurnIntent = 3,
        C2S_RiftStepActivation = 4,
        C2S_BasicAttackIntent = 5,
        C2S_UseAbility = 6,
        C2S_Ping = 7,

        // ========= S2C =========
        S2C_JoinSuccess = 101,
        S2C_JoinFailed = 102,
        S2C_EntityStateUpdate = 103,
        S2C_RiftStepInitiated = 104,
        S2C_ResourceUpdate = 105,
        S2C_CombatEvent = 106,
        S2C_SpawnProjectile = 107,
        S2C_SystemBroadcast = 108,
        S2C_Pong = 109,

        // ========= Failure Feedback =========
        S2C_BasicAttackFailed = 120,
        S2C_RiftStepFailed = 121,
        S2C_AbilityFailed = 122,

        // ========= Internal =========
        Internal_Ping = 250,
        Internal_Pong = 251
    };

} // namespace RiftHandler
