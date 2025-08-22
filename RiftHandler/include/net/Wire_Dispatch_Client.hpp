#pragma once
#include <cstdint>
#include <vector>
#include "../../src/core/serialization/rfh_wire_endian_and_serializers.hpp"
#include "../../src/core/s2c_messages/s2c_messages.hpp"
#include "../../src/core/serialization/rfh_wire_core.hpp"

using namespace RiftHandler::Wire;


namespace RiftClientDispatch {
	struct IHandlers {
		virtual ~IHandlers() = default;
		virtual void On(const RiftHandler::S2C::S2C_PongMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_JoinSuccessMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_JoinFailedMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_ResourceUpdateMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_BasicAttackFailedMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_RiftStepFailedMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_AbilityFailedMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_EntityStateUpdateMsg&) = 0;
		virtual void On(const RiftHandler::S2C::S2C_RiftStepInitiatedMsg&) = 0;
		virtual void On(const RiftHandler::S2C::SnapshotMsg&) = 0;
		virtual void On(const RiftHandler::S2C::EffectMsg&) = 0;
	};




	inline bool DispatchS2C(const uint8_t* data, size_t len, IHandlers& h) {
		using namespace RiftHandler; using namespace Wire;
		Header hdr{}; size_t off = 0; if (!UnpackHeader(data, off, len, hdr)) return false;
		switch (static_cast<Kind>(hdr.kind)) {
		case Kind::S2C_Pong: { S2C::S2C_PongMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_JoinSuccess: { S2C::S2C_JoinSuccessMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_JoinFailed: { S2C::S2C_JoinFailedMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_ResourceUpdate: { S2C::S2C_ResourceUpdateMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_BasicAttackFailed: { S2C::S2C_BasicAttackFailedMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_RiftStepFailed: { S2C::S2C_RiftStepFailedMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_AbilityFailed: { S2C::S2C_AbilityFailedMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_EntityStateUpdate: { S2C::S2C_EntityStateUpdateMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_RiftStepInitiated: { S2C::S2C_RiftStepInitiatedMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_Snapshot: { S2C::SnapshotMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		case Kind::S2C_Effect: { S2C::EffectMsg m{}; uint16_t v{}; if (!Unpack(data, len, m, &v)) return false; h.On(m); return true; }
		default: return false;
		}
	}
}