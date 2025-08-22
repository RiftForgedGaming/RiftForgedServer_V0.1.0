// ===================== RFH_EventAdapter.hpp =====================
#pragma once

#include "../../src/core/c2s_messages/c2s_messages.hpp"
#include "../../src/core/common_types/common_types.hpp"
#include "include/RiftEventBus.hpp"
#include <string>

namespace RFHAdapter {


	namespace Detail {
		template<typename T>
		void EmitAs(const T& msg) {
			Rift::RiftEventBus::Emit<T>(msg);
		}
	}


	inline void EmitTyped(const std::string& eventName, const void* msg) {
		using namespace RiftHandler::C2S; // Must match the namespace where messages are defined


		if (eventName == "C2S_JoinRequest")
			Detail::EmitAs(*reinterpret_cast<const JoinRequestMsg*>(msg));
		else if (eventName == "C2S_MovementInput")
			Detail::EmitAs(*reinterpret_cast<const MovementInputMsg*>(msg));
		else if (eventName == "C2S_TurnIntent")
			Detail::EmitAs(*reinterpret_cast<const TurnIntentMsg*>(msg));
		else if (eventName == "C2S_BasicAttackIntent")
			Detail::EmitAs(*reinterpret_cast<const BasicAttackIntentMsg*>(msg));
		else if (eventName == "C2S_UseAbility")
			Detail::EmitAs(*reinterpret_cast<const UseAbilityMsg*>(msg));
		else if (eventName == "C2S_RiftStepActivation")
			Detail::EmitAs(*reinterpret_cast<const RiftStepActivationMsg*>(msg));
		else if (eventName == "C2S_Ping")
			Detail::EmitAs(*reinterpret_cast<const PingMsg*>(msg));
		// Add more mappings as needed
	}


} // namespace RFHAdapter