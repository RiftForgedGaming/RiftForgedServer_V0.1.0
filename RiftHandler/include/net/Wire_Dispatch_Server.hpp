#pragma once
#include <cstdint>
#include <vector>
#include "../../src/core/serialization/rfh_wire_endian_and_serializers.hpp"
#include "../../src/core/serialization/rfh_wire_core.hpp"
#include "../../src/core/c2s_messages/c2s_messages.hpp"

using namespace RiftHandler::Wire;

namespace RiftServerDispatch {
	struct IHandlers {
		virtual ~IHandlers() = default;
		virtual void On(const RiftHandler::C2S::MovementInputMsg&) = 0;
		virtual void On(const RiftHandler::C2S::TurnIntentMsg&) = 0;
		virtual void On(const RiftHandler::C2S::RiftStepActivationMsg&) = 0;
		virtual void On(const RiftHandler::C2S::BasicAttackIntentMsg&) = 0;
		virtual void On(const RiftHandler::C2S::UseAbilityMsg&) = 0;
		virtual void On(const RiftHandler::C2S::PingMsg&) = 0;
		virtual void On(const RiftHandler::C2S::JoinRequestMsg&) = 0;
		virtual void On(const RiftHandler::C2S::InteractMsg&) = 0;
	};


	inline bool DispatchC2S(const uint8_t* data, size_t len, IHandlers& h) {
		using namespace RiftHandler; using namespace Wire;
		Header hdr{}; size_t off = 0; if (!UnpackHeader(data, off, len, hdr)) return false;
		switch (static_cast<Kind>(hdr.kind)) {
		case Kind::C2S_MovementInput: { C2S::MovementInputMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_TurnIntent: { C2S::TurnIntentMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_RiftStepRequest: { C2S::RiftStepActivationMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_BasicAttackStart: { C2S::BasicAttackIntentMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_AbilityCastRequest: { C2S::UseAbilityMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_UseInteract: { C2S::InteractMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_Ping: { C2S::PingMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::C2S_JoinRequest: { C2S::JoinRequestMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		default: return false;
		}
	}
}