// Implementations of Pack/Unpack declared in S2C message structs.
// Adjust include paths to your tree layout as needed.
#include "pch.h"
#include <cstddef>
#include <utility>
#include "../s2c_messages/s2c_messages.hpp"            // <- adjust: path to your header
#include "../../../include/serialization/SerializeUtils.hpp"          // <- adjust: path to SerializeUtils

using namespace SerializeUtils;


namespace RiftHandler::S2C {


	// ========================= EntityState =========================
	void EntityState::Pack(std::vector<uint8_t>& out) const {
		PackScalar(out, entity_id);
		PackVec3(out, position);
		PackBool(out, is_active);
		PackQuaternion(out, orientation);
		PackScalar(out, current_health);
		PackScalar(out, max_health);
		PackScalar(out, current_will);
		PackScalar(out, max_will);


		// AnimState is not an enum in your tree; pack it as a trivially copyable blob.
		static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable or provide custom Pack/Unpack");
		PackScalar(out, anim);


		PackScalar(out, animation_state_id);
		PackBool(out, alive);
		PackEnumVector(out, active_status_effects);
	}


	bool EntityState::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
		if (!UnpackScalar(data, offset, max_len, entity_id)) return false;
		if (!UnpackVec3(data, offset, max_len, position)) return false;
		if (!UnpackBool(data, offset, max_len, is_active)) return false;
		if (!UnpackQuaternion(data, offset, max_len, orientation)) return false;
		if (!UnpackScalar(data, offset, max_len, current_health)) return false;
		if (!UnpackScalar(data, offset, max_len, max_health)) return false;
		if (!UnpackScalar(data, offset, max_len, current_will)) return false;
		if (!UnpackScalar(data, offset, max_len, max_will)) return false;


		static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable or provide custom Pack/Unpack");
		if (!UnpackScalar(data, offset, max_len, anim)) return false;


		if (!UnpackScalar(data, offset, max_len, animation_state_id)) return false;
		if (!UnpackBool(data, offset, max_len, alive)) return false;
		if (!UnpackEnumVector(data, offset, max_len, active_status_effects)) return false;
		return true;
	}


	// ========================= SnapshotMsg =========================
	void SnapshotMsg::Pack(std::vector<uint8_t>& out) const {
		PackScalar(out, server_tick);
		// IMPORTANT: EntityState is NOT trivially copyable (contains std::vector),
		// so use struct-vector helpers (calls EntityState::Pack for each item).
		PackStructVector(out, entity_states);
	}


	bool SnapshotMsg::Unpack(const uint8_t* data, size_t max_len) {
		size_t offset = 0;
		if (!UnpackScalar(data, offset, max_len, server_tick)) return false;
		if (!UnpackStructVector(data, offset, max_len, entity_states)) return false;
		return true;
	}


	// ========================= EffectParam =========================
	void EffectParam::Pack(std::vector<uint8_t>& out) const {
		PackScalar(out, key);
		PackScalar(out, value);
	}


	bool EffectParam::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
		return UnpackScalar(data, offset, max_len, key)
			&& UnpackScalar(data, offset, max_len, value);
	}


	// ========================= EffectData =========================
	void EffectData::Pack(std::vector<uint8_t>& out) const {
		PackScalar(out, effect_id);
		PackStructVector(out, params);
	}


	bool EffectData::Unpack(const uint8_t* data, size_t& offset, size_t max_len) {
		return UnpackScalar(data, offset, max_len, effect_id)
			&& UnpackStructVector(data, offset, max_len, params);
	}
	// ========================= EffectMsg =========================
// NOTE: field name `effect_id` is a vector here; keeping as-is to match your header.
	void EffectMsg::Pack(std::vector<uint8_t>& out) const {
		PackStructVector(out, effect_id); // vector<EffectData>
		PackScalar(out, entity_id);
		PackVec3(out, position);
		PackScalar(out, intensity);
		PackScalar(out, server_tick);
	}


	bool EffectMsg::Unpack(const uint8_t* data, size_t max_len) {
		size_t offset = 0;
		return UnpackStructVector(data, offset, max_len, effect_id)
			&& UnpackScalar(data, offset, max_len, entity_id)
			&& UnpackVec3(data, offset, max_len, position)
			&& UnpackScalar(data, offset, max_len, intensity)
			&& UnpackScalar(data, offset, max_len, server_tick);
	}


} // namespace RiftHandler::S2C