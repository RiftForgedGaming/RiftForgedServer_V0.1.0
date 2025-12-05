// rfh_serializer.hpp
#pragma once
// If you see MSVC C4828 UTF-8 warnings, either add /utf-8 to your project
// or uncomment the pragma below.
// #pragma execution_character_set("utf-8")

#include <vector>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <stdexcept>
#include "include/RiftShared/Math.hpp"

#include "../../src/core/s2c_messages/s2c_messages.hpp"
#include "../../src/core/c2s_inputmsg/c2s_inputmsg.hpp"
#include "../../src/core/c2s_messages/c2s_messages.hpp"

// No using-directives here to avoid polluting namespaces.

namespace RiftHandler {

    // ---- Trivially-copyable sanity checks for hot-path PODs ----
    static_assert(std::is_trivially_copyable_v<S2C::EffectParam>, "EffectParam must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<C2S::InputMessage>, "InputMessage must be trivially copyable");

    // ---------------- Generic trivial copy pack/unpack ----------------
    template<typename T>
    inline std::vector<uint8_t> PackTrivial(const T& msg) {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        std::vector<uint8_t> buffer(sizeof(T));
        std::memcpy(buffer.data(), &msg, sizeof(T));
        return buffer;
    }

    template<typename T>
    inline bool UnpackTrivial(const std::vector<uint8_t>& buffer, T& msg) {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        if (buffer.size() != sizeof(T)) return false;
        std::memcpy(&msg, buffer.data(), sizeof(T));
        return true;
    }

    // ====================================================================
    // Public API (keep in sync with /src/api/rfh_serializer.cpp)
    // ====================================================================

    // -------- C2S --------
    std::vector<uint8_t> Pack(const C2S::InputMessage& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, C2S::InputMessage& msg);

    // -------- S2C --------
    // Delegates to struct methods (SnapshotMsg::Pack/Unpack, etc.)
    std::vector<uint8_t> Pack(const S2C::SnapshotMsg& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, S2C::SnapshotMsg& msg);

    std::vector<uint8_t> Pack(const S2C::S2C_SpawnEffect& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, S2C::S2C_SpawnEffect& msg);

    std::vector<uint8_t> Pack(const S2C::S2C_RiftStep& msg);
    bool Unpack(const std::vector<uint8_t>& buffer, S2C::S2C_RiftStep& msg);

    // (If you later want standalone serializers for S2C::EffectData or EffectParam,
    // declare them here and implement by calling their member Pack/Unpack.)

} // namespace RiftHandler
