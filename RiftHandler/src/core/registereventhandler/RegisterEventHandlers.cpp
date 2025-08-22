// ===================== RegisterEventHandlers.cpp =====================
#include "pch.h"
#include "include/RiftEventBus.hpp"
#include "../../../include/RiftHandler/RFH_EventAdapter.hpp"
#include "../c2s_messages/c2s_messages.hpp"
#include "RegisterEventHandlers.hpp"

#include <iostream>


namespace RiftHandler {


	void RegisterEventHandlers() {
		using namespace Rift;
		using namespace RiftHandler::C2S;

		// Register client-to-server messages
		RiftEventBus::Subscribe<JoinRequestMsg>([](const JoinRequestMsg& msg) {
			std::cout << "[Handler] JoinRequestMsg received. Username: " << msg.username << "\n";
			// Route to AccountService/AuthService/etc. if needed
			});


		RiftEventBus::Subscribe<MovementInputMsg>([](const MovementInputMsg& msg) {
			std::cout << "[Handler] MovementInputMsg received. Direction: ("
				<< msg.local_direction_intent.x << ", "
				<< msg.local_direction_intent.y << ", "
				<< msg.local_direction_intent.z << ")\n";
			});


		RiftEventBus::Subscribe<TurnIntentMsg>([](const TurnIntentMsg& msg) {
			std::cout << "[Handler] TurnIntentMsg received. Yaw: " << msg.turn_delta_degrees << "\n";
			});


		RiftEventBus::Subscribe<BasicAttackIntentMsg>([](const BasicAttackIntentMsg& msg) {
			std::cout << "[Handler] BasicAttackIntentMsg received. EntityID: " << msg.source_entity_id << "\n";
			});


		RiftEventBus::Subscribe<UseAbilityMsg>([](const UseAbilityMsg& msg) {
			std::cout << "[Handler] UseAbilityMsg received. AbilityID: " << msg.ability_id << "\n";
			});


		RiftEventBus::Subscribe<RiftStepActivationMsg>([](const RiftStepActivationMsg& msg) {
			std::cout << "[Handler] RiftStepActivationMsg received. Position: ("
				<< msg.target_position.x << ", "
				<< msg.target_position.y << ", "
				<< msg.target_position.z << ")\n";
			});


		RiftEventBus::Subscribe<PingMsg>([](const PingMsg& msg) {
			std::cout << "[Handler] PingMsg received. Timestamp: " << msg.client_timestamp_ms << "\n";
			});


		// Server-to-client messages can also be emitted/handled if needed for backend logic
		// but are usually sent directly via RiftNet outbound


		std::cout << "[RegisterEventHandlers] All handlers registered successfully.\n";
	}


} // namespace RFH