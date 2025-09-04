// /src/api/rfh_serializer.cpp
#include "pch.h"  
#include "../../include/RiftHandler/rfh_serializer.hpp"
#include "../core/c2s_inputmsg/c2s_inputmsg.hpp"
#include "../core/c2s_messages/c2s_messages.hpp"
#include "../core/s2c_messages/s2c_messages.hpp"

namespace RiftHandler {

    using namespace RiftHandler::S2C;

    // -------- C2S::InputMessage (trivial) --------
    std::vector<uint8_t> Pack(const C2S::InputMessage& msg) {
        return PackTrivial(msg);
    }
    bool Unpack(const std::vector<uint8_t>& buffer, C2S::InputMessage& msg) {
        return UnpackTrivial(buffer, msg);
    }

    // -------- S2C::SnapshotMsg --------
    std::vector<uint8_t> Pack(const SnapshotMsg& msg) {
        std::vector<uint8_t> out;
        msg.Pack(out);
        return out;
    }
    bool Unpack(const std::vector<uint8_t>& buffer, SnapshotMsg& msg) {
        return msg.Unpack(buffer.data(), buffer.size());
    }

    // -------- S2C::S2C_SpawnEffect --------
    std::vector<uint8_t> Pack(const S2C_SpawnEffect& msg) {
        std::vector<uint8_t> out;
        msg.Pack(out);
        return out;
    }
    bool Unpack(const std::vector<uint8_t>& buffer, S2C_SpawnEffect& msg) {
        return msg.Unpack(buffer.data(), buffer.size());
    }

    // -------- S2C::S2C_RiftStep --------
    std::vector<uint8_t> Pack(const S2C_RiftStep& msg) {
        std::vector<uint8_t> out;
        msg.Pack(out);
        return out;
    }
    bool Unpack(const std::vector<uint8_t>& buffer, S2C_RiftStep& msg) {
        return msg.Unpack(buffer.data(), buffer.size());
    }

} // namespace RiftHandler
