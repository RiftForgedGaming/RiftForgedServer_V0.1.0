// File: RiftHandler/include/net/serialization/rfh_wire_pack.hpp
#pragma once

#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

#include "include/net/serialization/rfh_wire_core.hpp" // Kind, PackHeader, kVersion, kHeaderLenOffset, dependent_false_v

// ---------- ADL helper (GLOBAL namespace; not inside RiftHandler::Wire) ----------
// Enables: void PackBody(std::vector<uint8_t>&, const Msg&) found via ADL.
namespace rfh_adl_packbody {
    template<class Msg>
    inline auto call(std::vector<std::uint8_t>& out, const Msg& m)
        -> decltype(PackBody(out, m), void())
    {
        PackBody(out, m); // unqualified on purpose (ADL)
    }
}

namespace RiftHandler::Wire {

    // Optional but strongly recommended: compile-time binding Msg -> Kind.
    // Specialize this in role-specific pack shims.
    template<class Msg>
    struct ToKind;

    // ---- detection: member PackBody(out) ----_toggleable
    template<class Msg, class = void>
    struct has_member_packbody : std::false_type {};

    template<class Msg>
    struct has_member_packbody<Msg, std::void_t<
        decltype(std::declval<const Msg&>().PackBody(std::declval<std::vector<std::uint8_t>&>()))
        >> : std::true_type {};

    // ---- detection: ADL PackBody(out, msg) ----
    template<class Msg, class = void>
    struct has_adl_packbody : std::false_type {};

    template<class Msg>
    struct has_adl_packbody<Msg, std::void_t<
        decltype(rfh_adl_packbody::call(std::declval<std::vector<std::uint8_t>&>(), std::declval<const Msg&>()))
        >> : std::true_type {};

    inline void PatchU32LE(std::vector<std::uint8_t>& out, size_t offset, std::uint32_t v) {
        out[offset + 0] = static_cast<std::uint8_t>((v >> 0) & 0xFF);
        out[offset + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
        out[offset + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
        out[offset + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
    }

    // Packs: Header(kind/version/len) + Body(PackBody)
    template <class Msg>
    inline std::vector<std::uint8_t> Pack(Kind kind, const Msg& m, std::uint16_t version = kVersion)
    {
        std::vector<std::uint8_t> out;
        out.reserve(256);

        PackHeader(out, kind, /*payloadLen=*/0u, version);
        const size_t bodyStart = out.size();

        if constexpr (has_member_packbody<Msg>::value) {
            m.PackBody(out);
        }
        else if constexpr (has_adl_packbody<Msg>::value) {
            rfh_adl_packbody::call(out, m);
        }
        else {
            static_assert(dependent_false_v<Msg>,
                "No PackBody found. Provide Msg::PackBody(std::vector<uint8_t>&) or a free "
                "`void PackBody(std::vector<uint8_t>&, const Msg&)` in the message's namespace.");
        }

        const std::uint32_t bodyLen = static_cast<std::uint32_t>(out.size() - bodyStart);
        PatchU32LE(out, kHeaderLenOffset, bodyLen);
        return out;
    }

    template <class Msg>
    inline void PackAppend(std::vector<std::uint8_t>& out, Kind kind, const Msg& m, std::uint16_t version = kVersion)
    {
        const size_t hdrStart = out.size();

        PackHeader(out, kind, /*payloadLen=*/0u, version);
        const size_t bodyStart = out.size();

        if constexpr (has_member_packbody<Msg>::value) {
            m.PackBody(out);
        }
        else if constexpr (has_adl_packbody<Msg>::value) {
            rfh_adl_packbody::call(out, m);
        }
        else {
            static_assert(dependent_false_v<Msg>,
                "No PackBody found. Provide Msg::PackBody(std::vector<uint8_t>&) or a free "
                "`void PackBody(std::vector<uint8_t>&, const Msg&)` in the message's namespace.");
        }

        const std::uint32_t bodyLen = static_cast<std::uint32_t>(out.size() - bodyStart);
        PatchU32LE(out, hdrStart + kHeaderLenOffset, bodyLen);
    }

    // -----------------------------
    // Safe overloads (no explicit Kind)
    // -----------------------------
    template<class Msg>
    inline std::vector<std::uint8_t> Pack(const Msg& m, std::uint16_t version = kVersion) {
        return Pack(ToKind<Msg>::value, m, version);
    }

    template<class Msg>
    inline void PackAppend(std::vector<std::uint8_t>& out, const Msg& m, std::uint16_t version = kVersion) {
        PackAppend(out, ToKind<Msg>::value, m, version);
    }

} // namespace RiftHandler::Wire

namespace RiftHandler {
    template<class Msg>
    inline std::vector<std::uint8_t> Pack(const Msg& m) {
        return ::RiftHandler::Wire::Pack(m);
    }

    template<class Msg>
    inline void PackAppend(std::vector<std::uint8_t>& out, const Msg& m) {
        ::RiftHandler::Wire::PackAppend(out, m);
    }
}
