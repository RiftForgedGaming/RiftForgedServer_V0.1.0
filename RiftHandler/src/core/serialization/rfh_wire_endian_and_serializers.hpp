#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

// Adjust include path if needed:
#include "../common_types/common_types.hpp"
using namespace RiftHandler::Shared;
namespace RiftHandler::Wire {

    // -----------------------------
    // Endian helpers (little-endian wire format) — declarations + templates
    // -----------------------------
    namespace detail {
        // Implemented in .cpp
        bool     host_is_le();
        uint16_t bswap16(uint16_t v);
        uint32_t bswap32(uint32_t v);
        uint64_t bswap64(uint64_t v);

        // Explicit specializations we actually use
        template<class T> T to_le(T v);
        template<> inline uint16_t to_le<uint16_t>(uint16_t v) { return host_is_le() ? v : bswap16(v); }
        template<> inline uint32_t to_le<uint32_t>(uint32_t v) { return host_is_le() ? v : bswap32(v); }
        template<> inline uint64_t to_le<uint64_t>(uint64_t v) { return host_is_le() ? v : bswap64(v); }

        template<class T> inline T from_le(T v) { return to_le<T>(v); }

        // Implemented in .cpp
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
    // Enums — templates must stay in header
    // -----------------------------
    template<class E>
    inline void PackEnumLE(std::vector<uint8_t>& out, E e) {
        static_assert(std::is_enum_v<E>);
        using U = std::underlying_type_t<E>;
        PackScalarLE(out, static_cast<U>(e));
    }

    template<class E>
    inline bool UnpackEnumLE(const uint8_t* data, size_t& off, size_t max, E& e) {
        static_assert(std::is_enum_v<E>);
        using U = std::underlying_type_t<E>;
        U u{};
        if (!UnpackScalarLE(data, off, max, u)) return false;
        e = static_cast<E>(u);
        return true;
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
    // Generic vectors — templates must stay in header
    // Expects T to either be trivially copyable, or have:
    //   void Pack(std::vector<uint8_t>& out) const;
    //   bool Unpack(const uint8_t* data, size_t& off, size_t max);
    // -----------------------------
    template<class T>
    inline void PackVectorLE(std::vector<uint8_t>& out, const std::vector<T>& v) {
        PackScalarLE(out, static_cast<uint32_t>(v.size()));
        if constexpr (std::is_trivially_copyable_v<T>) {
            if (!v.empty()) {
                const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
                out.insert(out.end(), p, p + v.size() * sizeof(T));
            }
        }
        else {
            for (const auto& e : v) { e.Pack(out); }
        }
    }

    template<class T>
    inline bool UnpackVectorLE(const uint8_t* data, size_t& off, size_t max, std::vector<T>& v) {
        uint32_t n = 0; if (!UnpackScalarLE(data, off, max, n)) return false;
        v.clear(); v.reserve(n);
        if constexpr (std::is_trivially_copyable_v<T>) {
            size_t bytes = size_t(n) * sizeof(T);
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

} // namespace Wire
