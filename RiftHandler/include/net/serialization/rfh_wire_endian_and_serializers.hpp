// File: RiftHandler/include/net/serialization/rfh_wire_endian_and_serializers.hpp
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>
#include <utility>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/common_types/common_types.hpp"

namespace RiftHandler::Wire {

    // -----------------------------
    // Endian helpers (declarations + small templates)
    // -----------------------------
    namespace detail {
        // Implemented in the .cpp
        bool     host_is_le();
        uint16_t bswap16(uint16_t v);
        uint32_t bswap32(uint32_t v);
        uint64_t bswap64(uint64_t v);

        template<class T>
        inline T to_le(T v)
        {
            static_assert(std::is_integral_v<T>, "detail::to_le only supports integral types");

            if constexpr (sizeof(T) == 1) {
                return v;
            }
            else if constexpr (sizeof(T) == 2) {
                uint16_t u{};
                std::memcpy(&u, &v, 2);
                if (!host_is_le()) u = bswap16(u);
                std::memcpy(&v, &u, 2);
                return v;
            }
            else if constexpr (sizeof(T) == 4) {
                uint32_t u{};
                std::memcpy(&u, &v, 4);
                if (!host_is_le()) u = bswap32(u);
                std::memcpy(&v, &u, 4);
                return v;
            }
            else if constexpr (sizeof(T) == 8) {
                uint64_t u{};
                std::memcpy(&u, &v, 8);
                if (!host_is_le()) u = bswap64(u);
                std::memcpy(&v, &u, 8);
                return v;
            }
            else {
                static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8,
                    "detail::to_le unsupported integer size");
                return v; // unreachable; keeps compilers quiet
            }
        }

        template<class T> inline T from_le(T v) { return to_le(v); }

        // Implemented in the .cpp
        uint32_t f32_to_bits(float f);
        float    f32_from_bits(uint32_t u);
        uint64_t f64_to_bits(double d);
        double   f64_from_bits(uint64_t u);

        template<class T, class = void>
        struct has_member_pack : std::false_type {};
        template<class T>
        struct has_member_pack<T, std::void_t<
            decltype(std::declval<const T&>().Pack(std::declval<std::vector<uint8_t>&>()))
            >> : std::true_type {};
        template<class T>
        inline constexpr bool has_member_pack_v = has_member_pack<T>::value;

        template<class T, class = void>
        struct has_member_unpack : std::false_type {};
        template<class T>
        struct has_member_unpack<T, std::void_t<
            decltype(std::declval<T&>().Unpack(std::declval<const uint8_t*>(), std::declval<size_t&>(), std::declval<size_t>()))
            >> : std::true_type {};
        template<class T>
        inline constexpr bool has_member_unpack_v = has_member_unpack<T>::value;

        template<class T>
        inline constexpr bool is_byte_like_v =
            std::is_same_v<T, uint8_t> || std::is_same_v<T, std::byte>;

    } // namespace detail

    // -----------------------------
    // Pack/Unpack scalars - declarations (implemented in .cpp)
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
// Strong-id overloads (ONLY for true strong types)
// EntityID is a struct => safe distinct overload.
// -----------------------------
    static_assert(sizeof(RF::EntityID) == 4, "EntityID must remain 32-bit on-wire.");
    static_assert(std::is_trivially_copyable_v<RF::EntityID>, "EntityID must be trivially copyable.");

    inline void PackScalarLE(std::vector<uint8_t>& out, const RF::EntityID& eid) {
        PackScalarLE(out, static_cast<std::uint32_t>(eid.v)); // 4 bytes on-wire
    }

    inline bool UnpackScalarLE(const uint8_t* data, size_t& off, size_t max, RF::EntityID& eid) {
        std::uint32_t tmp = 0;
        if (!UnpackScalarLE(data, off, max, tmp)) return false; // 4 bytes on-wire
        eid.v = tmp;
        return true;
    }



    // -----------------------------
    // Enums - header-only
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

    // -----------------------------
    // Shared structs - declarations (implemented in .cpp)
    // -----------------------------
    void PackAnimStateLE(std::vector<uint8_t>& out, const RiftHandler::Shared::AnimState& a);
    bool UnpackAnimStateLE(const uint8_t* data, size_t& off, size_t max, RiftHandler::Shared::AnimState& a);

    // -----------------------------
    // Strings - declarations (implemented in .cpp)
    // -----------------------------
    void PackStringLE(std::vector<uint8_t>& out, const std::string& s);
    bool UnpackStringLE(const uint8_t* data, size_t& off, size_t max, std::string& s);

    // -----------------------------
    // Vec/Quat helpers - declarations (implemented in .cpp)
    // -----------------------------
    void PackVec3LE(std::vector<uint8_t>& out, const RF::Vec3& v);
    bool UnpackVec3LE(const uint8_t* data, size_t& off, size_t max, RF::Vec3& v);

    void PackQuatLE(std::vector<uint8_t>& out, const RF::Quaternion& q);
    bool UnpackQuatLE(const uint8_t* data, size_t& off, size_t max, RF::Quaternion& q);

    // -----------------------------
    // PackAnyLE / UnpackAnyLE
    // -----------------------------
    template<class T>
    inline void PackAnyLE(std::vector<uint8_t>& out, const T& v) {
        if constexpr (std::is_same_v<T, bool>) {
            PackBoolLE(out, v);
        }
        else if constexpr (std::is_same_v<T, std::string>) {
            PackStringLE(out, v);
        }
        else if constexpr (std::is_same_v<T, RF::Vec3>) {
            PackVec3LE(out, v);
        }
        else if constexpr (std::is_same_v<T, RF::Quaternion>) {
            PackQuatLE(out, v);
        }
        else if constexpr (std::is_same_v<T, RF::EntityID>) {
            PackScalarLE(out, v); // strong-id overload
        }
        else if constexpr (std::is_enum_v<T>) {
            PackEnumLE(out, v);
        }
        else if constexpr (std::is_integral_v<T> || std::is_floating_point_v<T>) {
            PackScalarLE(out, v);
        }
        else if constexpr (detail::has_member_pack_v<T>) {
            v.Pack(out);
        }
        else {
            static_assert(!sizeof(T), "PackAnyLE: no serializer for this type (add Pack/Unpack or a helper)");
        }
    }

    template<class T>
    inline bool UnpackAnyLE(const uint8_t* data, size_t& off, size_t max, T& v) {
        if constexpr (std::is_same_v<T, bool>) {
            return UnpackBoolLE(data, off, max, v);
        }
        else if constexpr (std::is_same_v<T, std::string>) {
            return UnpackStringLE(data, off, max, v);
        }
        else if constexpr (std::is_same_v<T, RF::Vec3>) {
            return UnpackVec3LE(data, off, max, v);
        }
        else if constexpr (std::is_same_v<T, RF::Quaternion>) {
            return UnpackQuatLE(data, off, max, v);
        }
        else if constexpr (std::is_same_v<T, RF::EntityID>) {
            return UnpackScalarLE(data, off, max, v); // strong-id overload
        }
        else if constexpr (std::is_enum_v<T>) {
            return UnpackEnumLE(data, off, max, v);
        }
        else if constexpr (std::is_integral_v<T> || std::is_floating_point_v<T>) {
            return UnpackScalarLE(data, off, max, v);
        }
        else if constexpr (detail::has_member_unpack_v<T>) {
            return v.Unpack(data, off, max);
        }
        else {
            static_assert(!sizeof(T), "UnpackAnyLE: no deserializer for this type (add Pack/Unpack or a helper)");
            return false;
        }
    }

    // -----------------------------
    // Generic vectors - header-only (safe wire format)
    // -----------------------------
    template<class T>
    inline void PackVectorLE(std::vector<uint8_t>& out, const std::vector<T>& v) {
        PackScalarLE(out, static_cast<uint32_t>(v.size()));

        if constexpr (detail::is_byte_like_v<T>) {
            if (!v.empty()) {
                const auto* p = reinterpret_cast<const uint8_t*>(v.data());
                out.insert(out.end(), p, p + v.size() * sizeof(T));
            }
        }
        else {
            for (const auto& e : v) {
                PackAnyLE(out, e);
            }
        }
    }

    template<class T>
    inline bool UnpackVectorLE(const uint8_t* data, size_t& off, size_t max, std::vector<T>& v) {
        uint32_t n = 0;
        if (!UnpackScalarLE(data, off, max, n)) return false;

        v.clear();
        v.reserve(n);

        if constexpr (detail::is_byte_like_v<T>) {
            const size_t bytes = size_t(n) * sizeof(T);
            if (off + bytes > max) return false;
            v.resize(n);
            if (bytes) std::memcpy(v.data(), data + off, bytes);
            off += bytes;
            return true;
        }
        else {
            for (uint32_t i = 0; i < n; ++i) {
                T t{};
                if (!UnpackAnyLE(data, off, max, t)) return false;
                v.emplace_back(std::move(t));
            }
            return true;
        }
    }

} // namespace RiftHandler::Wire
