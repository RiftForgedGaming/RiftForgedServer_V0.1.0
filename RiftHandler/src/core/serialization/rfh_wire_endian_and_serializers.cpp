// File: RiftHandler/src/core/serialization/rfh_wire_endian_and_serializers.cpp
#include <cstdint>
#include <vector>
#include <string>
#include <type_traits>
#include <cstring>

#if __has_include(<bit>)
#include <bit>
#endif

#include "include/common_types/common_types.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"

namespace RiftHandler::Wire {

    namespace detail {

        bool host_is_le() {
#if defined(__cpp_lib_endian) && __cpp_lib_endian >= 201907
#if __has_include(<bit>)
            return std::endian::native == std::endian::little;
#else
            const uint16_t x = 1; return *reinterpret_cast<const uint8_t*>(&x) == 1;
#endif
#else
            const uint16_t x = 1; return *reinterpret_cast<const uint8_t*>(&x) == 1;
#endif
        }

        uint16_t bswap16(uint16_t v) { return static_cast<uint16_t>((v >> 8) | (v << 8)); }

        uint32_t bswap32(uint32_t v) {
            return ((v & 0x000000FFu) << 24) |
                ((v & 0x0000FF00u) << 8) |
                ((v & 0x00FF0000u) >> 8) |
                ((v & 0xFF000000u) >> 24);
        }

        uint64_t bswap64(uint64_t v) {
            return  (v << 56) |
                ((v & 0x000000000000FF00ull) << 40) |
                ((v & 0x0000000000FF0000ull) << 24) |
                ((v & 0x00000000FF000000ull) << 8) |
                ((v & 0x000000FF00000000ull) >> 8) |
                ((v & 0x0000FF0000000000ull) >> 24) |
                ((v & 0x00FF000000000000ull) >> 40) |
                (v >> 56);
        }

        uint32_t f32_to_bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
        float    f32_from_bits(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
        uint64_t f64_to_bits(double d) { uint64_t u; std::memcpy(&u, &d, 8); return u; }
        double   f64_from_bits(uint64_t u) { double d; std::memcpy(&d, &u, 8); return d; }

    } // namespace detail

    // -------- Pack scalars --------
    void PackScalarLE(std::vector<uint8_t>& out, uint8_t v) { out.push_back(v); }
    void PackScalarLE(std::vector<uint8_t>& out, int8_t v) { out.push_back(static_cast<uint8_t>(v)); }

    void PackScalarLE(std::vector<uint8_t>& out, uint16_t v) {
        auto le = detail::to_le<uint16_t>(v);
        const auto* p = reinterpret_cast<const uint8_t*>(&le);
        out.insert(out.end(), p, p + 2);
    }

    void PackScalarLE(std::vector<uint8_t>& out, uint32_t v) {
        auto le = detail::to_le<uint32_t>(v);
        const auto* p = reinterpret_cast<const uint8_t*>(&le);
        out.insert(out.end(), p, p + 4);
    }

    void PackScalarLE(std::vector<uint8_t>& out, uint64_t v) {
        auto le = detail::to_le<uint64_t>(v);
        const auto* p = reinterpret_cast<const uint8_t*>(&le);
        out.insert(out.end(), p, p + 8);
    }

    void PackScalarLE(std::vector<uint8_t>& out, int16_t v) { PackScalarLE(out, static_cast<uint16_t>(v)); }
    void PackScalarLE(std::vector<uint8_t>& out, int32_t v) { PackScalarLE(out, static_cast<uint32_t>(v)); }
    void PackScalarLE(std::vector<uint8_t>& out, int64_t v) { PackScalarLE(out, static_cast<uint64_t>(v)); }
    void PackScalarLE(std::vector<uint8_t>& out, float v) { PackScalarLE(out, detail::f32_to_bits(v)); }
    void PackScalarLE(std::vector<uint8_t>& out, double v) { PackScalarLE(out, detail::f64_to_bits(v)); }
    void PackBoolLE(std::vector<uint8_t>& out, bool b) { out.push_back(b ? 1u : 0u); }

    // -------- Unpack scalars --------
    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint8_t& v) {
        if (off + 1 > max) return false;
        v = data[off++];
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int8_t& v) {
        uint8_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = static_cast<int8_t>(t);
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint16_t& v) {
        if (off + 2 > max) return false;
        std::memcpy(&v, data + off, 2);
        v = detail::from_le<uint16_t>(v);
        off += 2;
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint32_t& v) {
        if (off + 4 > max) return false;
        std::memcpy(&v, data + off, 4);
        v = detail::from_le<uint32_t>(v);
        off += 4;
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, uint64_t& v) {
        if (off + 8 > max) return false;
        std::memcpy(&v, data + off, 8);
        v = detail::from_le<uint64_t>(v);
        off += 8;
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int16_t& v) {
        uint16_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = static_cast<int16_t>(t);
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int32_t& v) {
        uint32_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = static_cast<int32_t>(t);
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, int64_t& v) {
        uint64_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = static_cast<int64_t>(t);
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, float& v) {
        uint32_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = detail::f32_from_bits(t);
        return true;
    }

    bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, double& v) {
        uint64_t t;
        if (!UnpackScalarLE(data, off, max, t)) return false;
        v = detail::f64_from_bits(t);
        return true;
    }

    bool UnpackBoolLE(const uint8_t* data, size_t& off, size_t max, bool& b) {
        if (off + 1 > max) return false;
        b = (data[off++] != 0);
        return true;
    }

    // -------- Strings --------
    void PackStringLE(std::vector<uint8_t>& out, const std::string& s) {
        PackScalarLE(out, static_cast<uint32_t>(s.size()));
        if (!s.empty()) out.insert(out.end(), s.begin(), s.end());
    }

    bool UnpackStringLE(const uint8_t* data, size_t& off, size_t max, std::string& s) {
        uint32_t n = 0;
        if (!UnpackScalarLE(data, off, max, n)) return false;
        if (off + n > max) return false;
        s.assign(reinterpret_cast<const char*>(data + off), n);
        off += n;
        return true;
    }

    // -------- Shared structs --------
    void PackAnimStateLE(std::vector<uint8_t>& out, const RiftHandler::Shared::AnimState& a) {
        PackScalarLE(out, a.current_anim_id);
        PackScalarLE(out, a.blend_state);
        PackScalarLE(out, a.blend_weight);
    }

    bool UnpackAnimStateLE(const uint8_t* data, size_t& off, size_t max, RiftHandler::Shared::AnimState& a) {
        return UnpackScalarLE(data, off, max, a.current_anim_id)
            && UnpackScalarLE(data, off, max, a.blend_state)
            && UnpackScalarLE(data, off, max, a.blend_weight);
    }

    // -------- Vec/Quat --------
    void PackVec3LE(std::vector<uint8_t>& out, const RF::Vec3& v) {
        PackScalarLE(out, v.x);
        PackScalarLE(out, v.y);
        PackScalarLE(out, v.z);
    }

    bool UnpackVec3LE(const uint8_t* data, size_t& off, size_t max, RF::Vec3& v) {
        return UnpackScalarLE(data, off, max, v.x)
            && UnpackScalarLE(data, off, max, v.y)
            && UnpackScalarLE(data, off, max, v.z);
    }

    void PackQuatLE(std::vector<uint8_t>& out, const RF::Quaternion& q) {
        PackScalarLE(out, q.x);
        PackScalarLE(out, q.y);
        PackScalarLE(out, q.z);
        PackScalarLE(out, q.w);
    }

    bool UnpackQuatLE(const uint8_t* data, size_t& off, size_t max, RF::Quaternion& q) {
        return UnpackScalarLE(data, off, max, q.x)
            && UnpackScalarLE(data, off, max, q.y)
            && UnpackScalarLE(data, off, max, q.z)
            && UnpackScalarLE(data, off, max, q.w);
    }

} // namespace RiftHandler::Wire
