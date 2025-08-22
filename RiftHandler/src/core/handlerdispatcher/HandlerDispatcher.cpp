// ===================== HandlerDispatcher.cpp =====================
#include "pch.h"
#include "../packet_types/packet_types.hpp"
#include "../c2s_messages/c2s_messages.hpp"
#include "../../../include/RiftHandler/rfh_public.hpp"
#include "include/RiftEventBus.hpp" // stubbed for now
#include "../../../include/Rifthandler/RFH_EventAdapter.hpp"

namespace RiftHandler {

    void DispatchIncomingPacket(PacketType type, const uint8_t* payload, uint32_t len) {
        using namespace C2S;

        switch (type) {
        case PacketType::C2S_JoinRequest: {
            if (len != sizeof(JoinRequestMsg)) return; // validation
            const auto* msg = reinterpret_cast<const JoinRequestMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_JoinRequest", msg);
            break;
        }

        case PacketType::C2S_MovementInput: {
            if (len != sizeof(MovementInputMsg)) return;
            const auto* msg = reinterpret_cast<const MovementInputMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_MovementInput", msg);
            break;
        }

        case PacketType::C2S_TurnIntent: {
            if (len != sizeof(TurnIntentMsg)) return;
            const auto* msg = reinterpret_cast<const TurnIntentMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_TurnIntent", msg);
            break;
        }

        case PacketType::C2S_BasicAttackIntent: {
            if (len != sizeof(BasicAttackIntentMsg)) return;
            const auto* msg = reinterpret_cast<const BasicAttackIntentMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_BasicAttackIntent", msg);
            break;
        }

        case PacketType::C2S_UseAbility: {
            if (len != sizeof(UseAbilityMsg)) return;
            const auto* msg = reinterpret_cast<const UseAbilityMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_UseAbility", msg);
            break;
        }

        case PacketType::C2S_RiftStepActivation: {
            if (len != sizeof(RiftStepActivationMsg)) return;
            const auto* msg = reinterpret_cast<const RiftStepActivationMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_RiftStepActivation", msg);
            break;
        }

        case PacketType::C2S_Ping: {
            if (len != sizeof(PingMsg)) return;
            const auto* msg = reinterpret_cast<const PingMsg*>(payload);
            RFHAdapter::EmitTyped("C2S_Ping", msg);
            break;
        }

        default:
            // Unknown or unhandled
            break;
        }
    }

} // namespace RiftHandler
