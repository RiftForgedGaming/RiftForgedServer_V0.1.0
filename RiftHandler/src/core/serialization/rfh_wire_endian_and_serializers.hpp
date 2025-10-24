// File: src/core/serialization/rfh_wire_endian_and_serializers.hpp
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include "../common_types/common_types.hpp" // Vec3, Quaternion

namespace RiftHandler::Wire {

    // Bring math types into scope for the helpers below.
    using RiftHandler::Shared::Vec3;
    using RiftHandler::Shared::Quaternion;

    // -----------------------------
    // Endian helpers (declarations + small templates)
    // -----------------------------
    namespace detail {
        // Implemented in the .cpp
        bool     host_is_le();
        uint16_t bswap16(uint16_t v);
        uint32_t bswap32(uint32_t v);
        uint64_t bswap64(uint64_t v);

        template<class T> T to_le(T v);
        template<> inline uint16_t to_le<uint16_t>(uint16_t v) { return host_is_le() ? v : bswap16(v); }
        template<> inline uint32_t to_le<uint32_t>(uint32_t v) { return host_is_le() ? v : bswap32(v); }
        template<> inline uint64_t to_le<uint64_t>(uint64_t v) { return host_is_le() ? v : bswap64(v); }

        template<class T> inline T from_le(T v) { return to_le<T>(v); }

        // Implemented in the .cpp
        uint32_t f32_to_bits(float f);
        float    f32_from_bits(uint32_t u);
        uint64_t f64_to_bits(double d);
        double   f64_from_bits(uint64_t u);
    } // namespace detail

    // -----------------------------
    // Pack/Unpack scalars — declarations (implemented in .cpp)
    // -----------------------------
    void PackScalarLE(std::vector<uint8_t>& out, uint8_t v);
    void PackScalarLE(std::vector<uint8_t>& out, int8_t v);
    void PackScalarLE(std::vector<uint8_t>& out, uint16_t v);
    void PackScalarLE(std::vector<uint8_t>& out, uint32_t v);
    void PackScalarLE(std::vector<uint8_t>& out, uint64_t v);
    void PackScalarLE(std::vector<uint8_t>& out, int16_t v);
    void PackScalarLE(std::vector<uint8_t>& out, int32_t v);
    void PackScalarLE(std::vector<uint8_t>& out, int64_t v);
    void PackScalarLE(std::vector<uint8_t>& out, float v);
    void PackScalarLE(std::vector<uint8_t>& out, double v);
    void PackBoolLE(std::vector<uint8_t>& out, bool b);

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint8_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int8_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint16_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint32_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint64_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int16_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int32_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int64_t& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, float& v);
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, double& v);
    bool UnpackBoolLE(const uint8_t* data, size_t& off, size_t max, bool& b);

    // -----------------------------
    // Enums — header-only (SFINAE restrict to enum types)
    // -----------------------------

    template<class E>
    inline void PackEnumLE(std::vector<uint8_t>& out, E e) {
        static_assert(std::is_enum_v<E>, "PackEnumLE requires an enum type");
        using U = std::underlying_type_t<E>;
        PackScalarLE(out, static_cast<U>(e));
    }

    template<class E>
    inline bool UnpackEnumLE(const uint8_t* data, size_t& off, size_t max, E& e) {
        static_assert(std::is_enum_v<E>, "UnpackEnumLE requires an enum type");
        using U = std::underlying_type_t<E>;
        U u{};
        if (!UnpackScalarLE(data, off, max, u)) return false;
        e = static_cast<E>(u);
        return true;
    }

    inline void PackEnumLE(std::vector<uint8_t>& out, RiftHandler::Shared::AnimState v) {
        using A = RiftHandler::Shared::AnimState;
        static_assert(std::is_trivially_copyable_v<A>, "AnimState must be trivially copyable");

        if constexpr (sizeof(A) == 1) {
            uint8_t u{};
            std::memcpy(&u, &v, sizeof(u));
            PackScalarLE(out, u);
        }
        else if constexpr (sizeof(A) == 2) {
            uint16_t u{};
            std::memcpy(&u, &v, sizeof(u));
            PackScalarLE(out, u);
        }
        else if constexpr (sizeof(A) == 4) {
            uint32_t u{};
            std::memcpy(&u, &v, sizeof(u));
            PackScalarLE(out, u);
        }
        else if constexpr (sizeof(A) == 8) {
            uint64_t u{};
            std::memcpy(&u, &v, sizeof(u));
            PackScalarLE(out, u);
        }
        else {
            static_assert(sizeof(A) == 1 || sizeof(A) == 2 || sizeof(A) == 4 || sizeof(A) == 8,
                "Unsupported AnimState size");
        }
    }

    inline bool UnpackEnumLE(const uint8_t* data, size_t& off, size_t max,
        RiftHandler::Shared::AnimState& v) {
        using A = RiftHandler::Shared::AnimState;
        static_assert(std::is_trivially_copyable_v<A>, "AnimState must be trivially copyable");

        if constexpr (sizeof(A) == 1) {
            uint8_t u{};  if (!UnpackScalarLE(data, off, max, u)) return false; std::memcpy(&v, &u, sizeof(u)); return true;
        }
        else if constexpr (sizeof(A) == 2) {
            uint16_t u{}; if (!UnpackScalarLE(data, off, max, u)) return false; std::memcpy(&v, &u, sizeof(u)); return true;
        }
        else if constexpr (sizeof(A) == 4) {
            uint32_t u{}; if (!UnpackScalarLE(data, off, max, u)) return false; std::memcpy(&v, &u, sizeof(u)); return true;
        }
        else if constexpr (sizeof(A) == 8) {
            uint64_t u{}; if (!UnpackScalarLE(data, off, max, u)) return false; std::memcpy(&v, &u, sizeof(u)); return true;
        }
        else {
            static_assert(sizeof(A) == 1 || sizeof(A) == 2 || sizeof(A) == 4 || sizeof(A) == 8,
                "Unsupported AnimState size");
            return false;
        }
    }
    // -----------------------------
    // Strings — declarations (implemented in .cpp)
    // -----------------------------
    void PackStringLE(std::vector<uint8_t>& out, const std::string& s);
    bool UnpackStringLE(const uint8_t* data, size_t& off, size_t max, std::string& s);

    // -----------------------------
    // Vec/Quat helpers — declarations (implemented in .cpp)
    // -----------------------------
    void PackVec3LE(std::vector<uint8_t>& out, const Vec3& v);
    bool UnpackVec3LE(const uint8_t* data, size_t& off, size_t max, Vec3& v);
    void PackQuatLE(std::vector<uint8_t>& out, const Quaternion& q);
    bool UnpackQuatLE(const uint8_t* data, size_t& off, size_t max, Quaternion& q);

    // -----------------------------
    // Generic vectors — header-only
    // -----------------------------
    template<class T>
    inline void PackVectorLE(std::vector<uint8_t>& out, const std::vector<T>& v) {
        PackScalarLE(out, static_cast<uint32_t>(v.size()));
        if constexpr (std::is_trivially_copyable_v<T>) {
            if (!v.empty()) {
                const auto* p = reinterpret_cast<const uint8_t*>(v.data());
                out.insert(out.end(), p, p + v.size() * sizeof(T));
            }
        }
        else {
            for (const auto& e : v) e.Pack(out);
        }
    }

    template<class T>
    inline bool UnpackVectorLE(const uint8_t* data, size_t& off, size_t max, std::vector<T>& v) {
        uint32_t n = 0; if (!UnpackScalarLE(data, off, max, n)) return false;
        v.clear(); v.reserve(n);
        if constexpr (std::is_trivially_copyable_v<T>) {
            const size_t bytes = size_t(n) * sizeof(T);
            if (off + bytes > max) return false;
            v.resize(n);
            if (bytes) std::memcpy(v.data(), data + off, bytes);
            off += bytes;
        }
        else {
            for (uint32_t i = 0; i < n; ++i) {
                T t{};
                if (!t.Unpack(data, off, max)) return false;
                v.emplace_back(std::move(t));
            }
        }
        return true;
    }
    template<>
    inline void PackVectorLE<std::string>(std::vector<uint8_t>& out,
        const std::vector<std::string>& v) {
        PackScalarLE(out, static_cast<uint32_t>(v.size()));
        for (const auto& s : v) {
            PackStringLE(out, s);  // uses your declared string helper
        }
    }

    template<>
    inline bool UnpackVectorLE<std::string>(const uint8_t* data, size_t& off, size_t max,
        std::vector<std::string>& v) {
        uint32_t n = 0;
        if (!UnpackScalarLE(data, off, max, n)) return false;
        v.clear(); v.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            std::string s;
            if (!UnpackStringLE(data, off, max, s)) return false;
            v.emplace_back(std::move(s));
        }
        return true;
    }

} // namespace RiftHandler::Wire
