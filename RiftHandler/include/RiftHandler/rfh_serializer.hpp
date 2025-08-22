// rfh_serializer.hpp
#pragma once
#include <vector>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <stdexcept>
#include "../../src/core/s2c_messages/s2c_messages.hpp"
#include "../../src/core/c2s_inputmsg/c2s_inputmsg.hpp"
#include "../../src/core/c2s_messages/c2s_messages.hpp"
#include "../serialization/SerializeUtils.hpp"

    using namespace SerializeUtils;
namespace RiftHandler {
    static_assert(std::is_trivially_copyable_v<S2C::EffectParam>, "EffectParam must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<C2S::InputMessage>, "InputMessage must be trivially copyable");
    //static_assert(std::is_trivially_copyable_v<S2C::EntityState>, "SnapshotEntity must be trivially copyable");

    // Generic trivial copy pack/unpack
    template<typename T>
    std::vector<uint8_t> PackTrivial(const T& msg) {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        std::vector<uint8_t> buffer(sizeof(T));
        std::memcpy(buffer.data(), &msg, sizeof(T));
        return buffer;
    }

    template<typename T>
    bool UnpackTrivial(const std::vector<uint8_t>& buffer, T& msg) {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        if (buffer.size() != sizeof(T)) return false;
        std::memcpy(&msg, buffer.data(), sizeof(T));
        return true;
    }
            // Trivial wrappers
    std::vector<uint8_t> Pack(const C2S::InputMessage& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, C2S::InputMessage& msg);

    std::vector<uint8_t> Pack(const S2C::SnapshotMsg& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, S2C::SnapshotMsg& msg);

    std::vector<uint8_t> Pack(const S2C::EffectMsg& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, S2C::EffectMsg& msg);

    //std::vector<uint8_t> Pack(const RiftHandler::C2S::MovementInputMsg& msg);
    //bool Unpack(const std::vector<uint8_t>& buffer, RiftHandler::C2S::MovementInputMsg& msg);

} // namespace RFH