// ===================== HandlerEventTypes.hpp =====================
#pragma once

namespace RiftHandler {

	// Use string keys to keep compatibility with dynamic event registration
	constexpr const char* C2S_JoinRequest = "C2S_JoinRequest";
	constexpr const char* C2S_MovementInput = "C2S_MovementInput";
	constexpr const char* C2S_TurnIntent = "C2S_TurnIntent";
	constexpr const char* C2S_RiftStepActivation = "C2S_RiftStepActivation";
	constexpr const char* C2S_BasicAttackIntent = "C2S_BasicAttackIntent";
	constexpr const char* C2S_UseAbility = "C2S_UseAbility";
	constexpr const char* C2S_Ping = "C2S_Ping";

	// Add S2C events if needed

} // namespace RiftHandler::Events
