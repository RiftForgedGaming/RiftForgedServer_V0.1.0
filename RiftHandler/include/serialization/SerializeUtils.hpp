#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <cstring>
#include <type_traits>
#include <stdexcept>
#include <array>
#include "../../src/core/common_types/common_types.hpp"

namespace SerializeUtils {

    using RiftHandler::Shared::Vec3;
    using RiftHandler::Shared::Quaternion;

    // ============================================================
    // Raw bytes (fixed-size, NOT length-prefixed)
    // ============================================================
    inline void PackRaw(std::vector<uint8_t>& out, const void* src, size_t n) {
        const auto* p = static_cast<const uint8_t*>(src);
        out.insert(out.end(), p, p + n);
    }

    inline bool UnpackRaw(const uint8_t* data, size_t& offset, size_t max_len, void* dst, size_t n) {
        if (offset + n > max_len) return false;
        std::memcpy(dst, data + offset, n);
        offset += n;
        return true;
    }

    // ============================================================
    // Scalars
    // ============================================================
    template<typename T>
    inline void PackScalar(std::vector<uint8_t>& out, T value) {
        static_assert(std::is_trivially_copyable_v<T>, "PackScalar requires trivially copyable type");
        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&value);
        out.insert(out.end(), ptr, ptr + sizeof(T));
    }

    template<typename T>
    inline bool UnpackScalar(const uint8_t* data, size_t& offset, size_t max_len, T& value) {
        static_assert(std::is_trivially_copyable_v<T>, "UnpackScalar requires trivially copyable type");
        if (offset + sizeof(T) > max_len) return false;
        std::memcpy(&value, data + offset, sizeof(T));
        offset += sizeof(T);
        return true;
    }

    // ============================================================
    // Enums (relaxed to allow AnimState POD as "enum-like")
    // ============================================================
    template<typename E>
    inline void PackEnum(std::vector<uint8_t>& out, E e) {
        if constexpr (std::is_enum_v<E>) {
            using U = std::underlying_type_t<E>;
            PackScalar(out, static_cast<U>(e));
        }
        else {
            // Special-case: allow RiftHandler::Shared::AnimState POD
            using ::RiftHandler::Shared::AnimState;
            static_assert(std::is_same_v<E, AnimState>,
                "PackEnum requires enum type, unless E == RiftHandler::Shared::AnimState");
            static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable");
            PackRaw(out, &e, sizeof(E));
        }
    }

    template<typename E>
    inline bool UnpackEnum(const uint8_t* data, size_t& offset, size_t max_len, E& e) {
        if constexpr (std::is_enum_v<E>) {
            using U = std::underlying_type_t<E>;
            U tmp{};
            if (!UnpackScalar(data, offset, max_len, tmp)) return false;
            e = static_cast<E>(tmp);
            return true;
        }
        else {
            using ::RiftHandler::Shared::AnimState;
            static_assert(std::is_same_v<E, AnimState>,
                "UnpackEnum requires enum type, unless E == RiftHandler::Shared::AnimState");
            static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable");
            return UnpackRaw(data, offset, max_len, &e, sizeof(E));
        }
    }

    // ============================================================
    // Bool
    // ============================================================
    inline void PackBool(std::vector<uint8_t>& out, bool value) {
        out.push_back(value ? 1u : 0u);
    }

    inline bool UnpackBool(const uint8_t* data, size_t& offset, size_t max_len, bool& value) {
        if (offset + 1 > max_len) return false;
        value = (data[offset++] != 0);
        return true;
    }

    // ============================================================
    // Strings (UTF-8 bytes, length-prefixed)
    // ============================================================
    inline void PackString(std::vector<uint8_t>& out, const std::string& str) {
        uint32_t len = static_cast<uint32_t>(str.size());
        PackScalar(out, len);
        if (!str.empty()) {
            const uint8_t* ptr = reinterpret_cast<const uint8_t*>(str.data());
            out.insert(out.end(), ptr, ptr + len);
        }
    }

    inline bool UnpackString(const uint8_t* data, size_t& offset, size_t max_len, std::string& out_str) {
        uint32_t len = 0;
        if (!UnpackScalar(data, offset, max_len, len)) return false;
        if (offset + len > max_len) return false;
        out_str.assign(reinterpret_cast<const char*>(data + offset), len);
        offset += len;
        return true;
    }

    // ============================================================
    // Raw bytes (length-prefixed)
    // ============================================================
    inline void PackBytes(std::vector<uint8_t>& out, const std::vector<uint8_t>& bytes) {
        uint32_t len = static_cast<uint32_t>(bytes.size());
        PackScalar(out, len);
        if (len) out.insert(out.end(), bytes.begin(), bytes.end());
    }

    inline bool UnpackBytes(const uint8_t* data, size_t& offset, size_t max_len, std::vector<uint8_t>& bytes) {
        uint32_t len = 0;
        if (!UnpackScalar(data, offset, max_len, len)) return false;
        if (offset + len > max_len) return false;
        bytes.assign(data + offset, data + offset + len);
        offset += len;
        return true;
    }

    // ============================================================
    // Generic Vector (POD / trivially copyable)
    // ============================================================
    template<typename T>
    inline void PackVector(std::vector<uint8_t>& out, const std::vector<T>& vec) {
        static_assert(std::is_trivially_copyable_v<T>, "PackVector requires trivially copyable element type");
        uint32_t len = static_cast<uint32_t>(vec.size());
        PackScalar(out, len);
        if (len) {
            const uint8_t* begin = reinterpret_cast<const uint8_t*>(vec.data());
            const uint8_t* end = begin + (static_cast<size_t>(len) * sizeof(T));
            out.insert(out.end(), begin, end);
        }
    }

    template<typename T>
    inline bool UnpackVector(const uint8_t* data, size_t& offset, size_t max_len, std::vector<T>& vec) {
        static_assert(std::is_trivially_copyable_v<T>, "UnpackVector requires trivially copyable element type");
        uint32_t len = 0;
        if (!UnpackScalar(data, offset, max_len, len)) return false;
        const size_t total = static_cast<size_t>(len) * sizeof(T);
        if (offset + total > max_len) return false;
        vec.resize(len);
        if (total) std::memcpy(vec.data(), data + offset, total);
        offset += total;
        return true;
    }

    // ============================================================
    // Vector of Enums (also allows AnimState POD)
    // ============================================================
    template<typename E>
    inline void PackEnumVector(std::vector<uint8_t>& out, const std::vector<E>& vec) {
        uint32_t len = static_cast<uint32_t>(vec.size());
        PackScalar(out, len);
        if constexpr (std::is_enum_v<E>) {
            for (const auto& e : vec) PackEnum(out, e);
        }
        else {
            using ::RiftHandler::Shared::AnimState;
            static_assert(std::is_same_v<E, AnimState>,
                "PackEnumVector requires enum type, unless E == RiftHandler::Shared::AnimState");
            static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable");
            if (len) {
                const uint8_t* begin = reinterpret_cast<const uint8_t*>(vec.data());
                const uint8_t* end = begin + (static_cast<size_t>(len) * sizeof(E));
                out.insert(out.end(), begin, end);
            }
        }
    }

    template<typename E>
    inline bool UnpackEnumVector(const uint8_t* data, size_t& offset, size_t max_len, std::vector<E>& vec) {
        uint32_t len = 0;
        if (!UnpackScalar(data, offset, max_len, len)) return false;
        vec.clear(); vec.resize(len);
        if constexpr (std::is_enum_v<E>) {
            for (uint32_t i = 0; i < len; ++i) {
                if (!UnpackEnum(data, offset, max_len, vec[i])) return false;
            }
        }
        else {
            using ::RiftHandler::Shared::AnimState;
            static_assert(std::is_same_v<E, AnimState>,
                "UnpackEnumVector requires enum type, unless E == RiftHandler::Shared::AnimState");
            static_assert(std::is_trivially_copyable_v<AnimState>, "AnimState must be trivially copyable");
            const size_t total = static_cast<size_t>(len) * sizeof(E);
            if (offset + total > max_len) return false;
            if (total) std::memcpy(vec.data(), data + offset, total);
            offset += total;
        }
        return true;
    }

    // ============================================================
    // Vector of Structs (with Pack/Unpack methods)
    // ============================================================
    template<typename T>
    inline void PackStructVector(std::vector<uint8_t>& out, const std::vector<T>& vec) {
        uint32_t len = static_cast<uint32_t>(vec.size());
        PackScalar(out, len);
        for (const auto& item : vec) item.Pack(out);
    }

    template<typename T>
    inline bool UnpackStructVector(const uint8_t* data, size_t& offset, size_t max_len, std::vector<T>& vec) {
        uint32_t len = 0;
        if (!UnpackScalar(data, offset, max_len, len)) return false;
        vec.clear(); vec.reserve(len);
        for (uint32_t i = 0; i < len; ++i) {
            T t{};
            if (!t.Unpack(data, offset, max_len)) return false;
            vec.emplace_back(std::move(t));
        }
        return true;
    }

    // ============================================================
    // Fixed-size arrays
    // ============================================================
    template<typename T, std::size_t N>
    inline void PackArray(std::vector<uint8_t>& out, const std::array<T, N>& arr) {
        static_assert(std::is_trivially_copyable_v<T>, "PackArray requires trivially copyable element type");
        if constexpr (N > 0) {
            const uint8_t* begin = reinterpret_cast<const uint8_t*>(arr.data());
            const uint8_t* end = begin + (N * sizeof(T));
            out.insert(out.end(), begin, end);
        }
    }

    template<typename T, std::size_t N>
    inline bool UnpackArray(const uint8_t* data, size_t& offset, size_t max_len, std::array<T, N>& arr) {
        static_assert(std::is_trivially_copyable_v<T>, "UnpackArray requires trivially copyable element type");
        constexpr size_t total = N * sizeof(T);
        if (offset + total > max_len) return false;
        if constexpr (N > 0) std::memcpy(arr.data(), data + offset, total);
        offset += total;
        return true;
    }

    // ============================================================
    // Math Types
    // ============================================================
    inline void PackVec3(std::vector<uint8_t>& out, const Vec3& v) {
        PackScalar(out, v.x);
        PackScalar(out, v.y);
        PackScalar(out, v.z);
    }

    inline bool UnpackVec3(const uint8_t* data, size_t& offset, size_t max_len, Vec3& v) {
        return UnpackScalar(data, offset, max_len, v.x) &&
            UnpackScalar(data, offset, max_len, v.y) &&
            UnpackScalar(data, offset, max_len, v.z);
    }

    inline void PackQuaternion(std::vector<uint8_t>& out, const Quaternion& q) {
        PackScalar(out, q.x);
        PackScalar(out, q.y);
        PackScalar(out, q.z);
        PackScalar(out, q.w);
    }

    inline bool UnpackQuaternion(const uint8_t* data, size_t& offset, size_t max_len, Quaternion& q) {
        return UnpackScalar(data, offset, max_len, q.x) &&
            UnpackScalar(data, offset, max_len, q.y) &&
            UnpackScalar(data, offset, max_len, q.z) &&
            UnpackScalar(data, offset, max_len, q.w);
    }

} // namespace SerializeUtils
