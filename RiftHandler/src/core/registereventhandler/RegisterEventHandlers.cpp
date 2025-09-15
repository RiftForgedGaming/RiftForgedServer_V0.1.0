// ===================== RegisterEventHandlers.cpp =====================
#include "pch.h"
#include "include/RiftEventBus.hpp"
#include "../../../include/RiftHandler/RFH_EventAdapter.hpp"

#include "../c2s_messages/c2s_messages.hpp"
#include "../s2c_messages/s2c_messages.hpp" // (optional) if you later emit S2C from here

#include "RegisterEventHandlers.hpp"

#include <iostream>
#include <iomanip>   // std::boolalpha, std::hex

namespace RiftHandler {

    // --- tiny helper for readable logs
    static const char* ToString(C2S::RiftStepDirectionalIntent d) {
        using D = C2S::RiftStepDirectionalIntent;
        switch (d) {
        case D::Default_Backward:     return "Default_Backward";
        case D::Intentional_Forward:  return "Intentional_Forward";
        case D::Intentional_Backward: return "Intentional_Backward";
        case D::Intentional_Left:     return "Intentional_Left";
        case D::Intentional_Right:    return "Intentional_Right";
        default:                      return "Unknown";
        }
    }

    void RegisterEventHandlers() {
        using namespace Rift;
        using namespace RiftHandler::C2S;

        // ---- Join
        RiftEventBus::Subscribe<JoinRequestMsg>([](const JoinRequestMsg& msg) {
            std::cout << "[Handler] JoinRequestMsg username=\"" << msg.username << "\" ts=" << msg.client_timestamp_ms << "\n";
            // TODO: route to Account/Auth service
            });

        // ---- Movement
        RiftEventBus::Subscribe<MovementInputMsg>([](const MovementInputMsg& msg) {
            std::cout << "[Handler] MovementInput "
                << "dir=(" << msg.local_direction_intent.x << ", "
                << msg.local_direction_intent.y << ", "
                << msg.local_direction_intent.z << ") "
                << "aim=(" << msg.aim_direction.x << ", "
                << msg.aim_direction.y << ", "
                << msg.aim_direction.z << ") "
                << "sprint=" << std::boolalpha << msg.is_sprinting
                << " jump=" << std::boolalpha << msg.is_jumping
                << " crouch=" << std::boolalpha << msg.is_crouching
                << " stance=" << static_cast<unsigned>(msg.stance)
                << " seq=" << msg.input_sequence
                << " ts=" << msg.client_timestamp_ms
                << "\n";
            });

        // ---- Turn
        RiftEventBus::Subscribe<TurnIntentMsg>([](const TurnIntentMsg& msg) {
            std::cout << "[Handler] TurnIntent yawDelta=" << msg.turn_delta_degrees
                << " ts=" << msg.client_timestamp_ms << "\n";
            });

        // ---- Basic Attack
        RiftEventBus::Subscribe<BasicAttackIntentMsg>([](const BasicAttackIntentMsg& msg) {
            std::cout << "[Handler] BasicAttack src=" << msg.source_entity_id
                << " tgt=" << msg.target_entity_id
                << " aim=(" << msg.aim_direction.x << ", "
                << msg.aim_direction.y << ", "
                << msg.aim_direction.z << ") "
                << " ts=" << msg.client_timestamp_ms << "\n";
            });

        // ---- Ability
        RiftEventBus::Subscribe<UseAbilityMsg>([](const UseAbilityMsg& msg) {
            std::cout << "[Handler] UseAbility id=" << msg.ability_id
                << " tgt=" << msg.target_entity_id
                << " at=(" << msg.target_position.x << ", "
                << msg.target_position.y << ", "
                << msg.target_position.z << ") "
                << " ts=" << msg.client_timestamp_ms << "\n";
            });

        // ---- RiftStep (UPDATED: no unconditional target_position; flags + optional hint)
        RiftEventBus::Subscribe<RiftStepActivationMsg>([](const RiftStepActivationMsg& msg) {
            std::cout << "[Handler] RiftStepActivation "
                << "intent=" << ToString(msg.directional_intent)
                << " flags=0x" << std::hex << msg.flags << std::dec
                << " ts=" << msg.client_timestamp_ms;

            if (msg.flags & RiftHandler::C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET) {
                std::cout << " hint=("
                    << msg.client_hint_target.x << ", "
                    << msg.client_hint_target.y << ", "
                    << msg.client_hint_target.z << ")";
            }
            else {
                std::cout << " hint=<none>";
            }
            std::cout << "\n";

            // TODO: route to your gameplay system:
            // Game::OnRiftStepActivation(connId?, msg);
            // If you want connId here, wrap messages in an envelope in RFH_EventAdapter.
            });

        // ---- Ping
        RiftEventBus::Subscribe<PingMsg>([](const PingMsg& msg) {
            std::cout << "[Handler] Ping ts=" << msg.client_timestamp_ms << "\n";
            });

        std::cout << "[RegisterEventHandlers] All handlers registered successfully.\n";
    }

} // namespace RiftHandler
