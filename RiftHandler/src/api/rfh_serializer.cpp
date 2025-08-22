// File: rfh_serializer.cpp
#include "pch.h"
#include "../../include/RiftHandler/rfh_serializer.hpp"
#include "../core/c2s_inputmsg/c2s_inputmsg.hpp"
#include "../core/c2s_messages/c2s_messages.hpp"
#include "../core/s2c_messages/s2c_messages.hpp"

namespace RiftHandler {
	
	using namespace RiftHandler::S2C;
    // Trivial
    std::vector<uint8_t> Pack(const C2S::InputMessage& msg) {
        return PackTrivial(msg);
    }

    bool Unpack(const std::vector<uint8_t>& buffer, C2S::InputMessage& msg) {
        return UnpackTrivial(buffer, msg);
    }

    std::vector<uint8_t> Pack(const SnapshotMsg& msg) {
        std::vector<uint8_t> buffer;

        auto append = [&](const void* src, size_t size) {
            size_t oldSize = buffer.size();
            buffer.resize(oldSize + size);
            std::memcpy(buffer.data() + oldSize, src, size);
            };

        append(&msg.server_tick, sizeof(uint32_t));

        uint32_t numEntities = static_cast<uint32_t>(msg.entity_states.size());
        append(&numEntities, sizeof(uint32_t));

        if (!msg.entity_states.empty()) {
            append(msg.entity_states.data(), sizeof(EntityState) * numEntities);
        }

        return buffer;
    }

    bool Unpack(const std::vector<uint8_t>& buffer, SnapshotMsg& msg) {
        const uint8_t* data = buffer.data();
        size_t size = buffer.size();
        size_t offset = 0;

        auto read = [&](void* dest, size_t len) -> bool {
            if (offset + len > size) return false;
            std::memcpy(dest, data + offset, len);
            offset += len;
            return true;
            };

        if (!read(&msg.server_tick, sizeof(uint32_t))) return false;

        uint32_t numEntities = 0;
        if (!read(&numEntities, sizeof(uint32_t))) return false;

        msg.entity_states.resize(numEntities);
        if (numEntities > 0) {
            if (!read(msg.entity_states.data(), sizeof(EntityState) * numEntities)) return false;
        }

        return offset == size;
    }

    std::vector<uint8_t> Pack(const EffectMsg& msg) {
        std::vector<uint8_t> buffer;

        auto append = [&](const void* src, size_t size) {
            size_t oldSize = buffer.size();
            buffer.resize(oldSize + size);
            std::memcpy(buffer.data() + oldSize, src, size);
            };

        append(&msg.server_tick, sizeof(uint32_t));

        uint32_t numEffects = static_cast<uint32_t>(msg.effect_id.size());
        append(&numEffects, sizeof(uint32_t));

        for (const auto& effect : msg.effect_id) {
            append(&effect.effect_id, sizeof(uint32_t));

            uint32_t numParams = static_cast<uint32_t>(effect.params.size());
            append(&numParams, sizeof(uint32_t));

            if (!effect.params.empty()) {
                append(effect.params.data(), numParams * sizeof(EffectParam));
            }
        }

        return buffer;
    }

    bool Unpack(const std::vector<uint8_t>& buffer, EffectMsg& msg) {
        const uint8_t* data = buffer.data();
        size_t size = buffer.size();
        size_t offset = 0;

        auto read = [&](void* dest, size_t len) -> bool {
            if (offset + len > size) return false;
            std::memcpy(dest, data + offset, len);
            offset += len;
            return true;
            };

        if (!read(&msg.server_tick, sizeof(uint32_t))) return false;

        uint32_t numEffects = 0;
        if (!read(&numEffects, sizeof(uint32_t))) return false;

        msg.effect_id.clear();
        msg.effect_id.reserve(numEffects);

        for (uint32_t i = 0; i < numEffects; ++i) {
            EffectData effect{};
            if (!read(&effect.effect_id, sizeof(uint32_t))) return false;

            uint32_t numParams = 0;
            if (!read(&numParams, sizeof(uint32_t))) return false;

            effect.params.resize(numParams);
            if (numParams > 0) {
                if (!read(effect.params.data(), sizeof(EffectParam) * numParams)) return false;
            }

            msg.effect_id.push_back(std::move(effect));
        }

        return offset == size;
    }

  /*  std::vector<uint8_t> Pack(const RiftHandler::C2S::MovementInputMsg& msg) {
        std::vector<uint8_t> buffer(sizeof(msg));
        std::memcpy(buffer.data(), &msg, sizeof(msg));
        return buffer;
    }

    bool Unpack(const std::vector<uint8_t>& buffer, RiftHandler::C2S::MovementInputMsg& msg) {
        if (buffer.size() != sizeof(msg)) return false;
        std::memcpy(&msg, buffer.data(), sizeof(msg));
        return true;
    }*/

   
} // namespace RFH
