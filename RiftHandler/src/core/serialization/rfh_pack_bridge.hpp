#pragma once
#include <vector>
#include <type_traits>
#include <concepts>
#include "include/RiftShared/Ids.hpp"
#include "rfh_wire_core.hpp" // Header, Kind, kVersion, PackHeader

// ADL trampoline: finds FREE PackBody(out, msg) in the message's namespace
namespace rfh_adl_pack_body {
    template<class Msg>
    inline auto call(std::vector<uint8_t>& out, const Msg& m)
        -> decltype(PackBody(out, m)) {
        return PackBody(out, m);
    }
}

namespace RiftHandler::Wire {

    // NOTE: ToKind<Msg>::value must be specialized in a shim (client C2S or server S2C).
    template<class Msg> struct ToKind;

    // Single canonical packer: header + body (member PackBody OR FREE PackBody via ADL)
    template<class Msg>
    inline void Pack(std::vector<uint8_t>& out, const Msg& m) {
        std::vector<uint8_t> body;
        body.reserve(128);

        // 1) Prefer member PackBody
        if constexpr (requires(const Msg & mm, std::vector<uint8_t>&buf) { { mm.PackBody(buf) } -> std::same_as<void>; }) {
            m.PackBody(body);
        }
        // 2) Else FREE PackBody via ADL (must live in the message's namespace)
        else if constexpr (requires(const Msg & mm, std::vector<uint8_t>&buf) { { rfh_adl_pack_body::call(buf, mm) } -> std::same_as<void>; }) {
            rfh_adl_pack_body::call(body, m);
        }
        else {
            static_assert(!sizeof(Msg),
                "No body packer found. Provide Msg::PackBody(std::vector<uint8_t>&) "
                "or a FREE PackBody(std::vector<uint8_t>&, const Msg&) in the message's namespace.");
        }

        const Header h{
            static_cast<uint16_t>(ToKind<Msg>::value),
            kVersion,
            static_cast<uint32_t>(body.size())
        };
        PackHeader(out, h);
        out.insert(out.end(), body.begin(), body.end());
    }

} // namespace RiftHandler::Wire

// Convenience front door: RiftHandler::Pack(out, msg) → Wire::Pack(out, msg)
namespace RiftHandler {
    template<class Msg>
    inline void Pack(std::vector<uint8_t>& out, const Msg& m) {
        ::RiftHandler::Wire::Pack(out, m);
    }
}
