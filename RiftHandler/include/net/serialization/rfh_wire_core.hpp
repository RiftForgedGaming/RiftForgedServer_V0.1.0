// File: RiftHandler/include/net/serialization/rfh_wire_core.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <concepts>
#include <type_traits>
#include <vector>

#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp" // Wire::PackScalarLE / Wire::UnpackScalarLE

// ---------- ADL helper (GLOBAL namespace; not inside RiftHandler::Wire) ----------
// Enables: bool Unpack(const uint8_t*, size_t&, size_t, Msg&) found via ADL.
namespace rfh_adl_unpack {
    template<class Msg>
    inline auto call(const uint8_t* d, size_t& o, size_t L, Msg& m)
        -> decltype(Unpack(d, o, L, m))
    {
        return Unpack(d, o, L, m); // unqualified on purpose (ADL)
    }
}

namespace RiftHandler::Wire {

    // -----------------------------
    // Packet kind IDs (single source of truth)
    // -----------------------------
    enum class Kind : std::uint16_t {

        // ==========================================================
        // Realtime S2C (10..99)
        // ==========================================================
        S2C_Pong = 10,
        S2C_JoinSuccess = 11,
        S2C_JoinFailed = 12,
        S2C_ResourceUpdate = 13,

        S2C_ActionAccepted = 21,
        S2C_ActionFailed = 22,

        S2C_Snapshot = 19,
        S2C_RiftStep = 23,
        S2C_SpawnEffect = 24,

        S2C_NPCQuestGiver = 25,
        S2C_NPCInteract = 26,
        S2C_EnvironmentInteract = 27,
        S2C_LootUpdate = 28,
        S2C_TradeUpdate = 29,
        S2C_QuestUpdate = 30,

        // ==========================================================
        // Realtime C2S (1000..1099)
        // ==========================================================
        C2S_MovementInput = 1000,
        C2S_TurnIntent = 1001,
        C2S_RiftStepActivation = 1002,
        C2S_BasicAttackIntent = 1003,
        C2S_UseAbility = 1004,
        C2S_Ping = 1005,
        C2S_JoinRequest = 1006,
        C2S_UseInteract = 1014,

        // ==========================================================
        // Launcher / Session C2S (0x1200..0x12FF)
        // ==========================================================
        
        //C2S_SessionToken = 0x1205,
        C2S_QuitMsg = 0x1206,

        // ==========================================================
        // Encrypted Auth C2S (1100..1199)
        // ==========================================================
        C2S_LoginCredentials = 1100,
        C2S_RedeemKey = 1101,
        C2S_SessionResume = 1102,

        // ==========================================================
        // Inventory / Loadout C2S (0x1800..0x18FF)
        // ==========================================================
        C2S_RequestInventory = 0x1801,
        C2S_SwapActiveSet = 0x1802,

        C2S_MoveGrid = 0x1804,
        C2S_EquipArmor = 0x1805,
        C2S_UnequipArmor = 0x1806,
        C2S_EquipWeapon = 0x1807,
        C2S_UnequipWeapon = 0x1808,
        C2S_ResizeGrid = 0x1809,
        C2S_SetActiveSet = 0x180A,

        // ==========================================================
        // Chat C2S (0x1900..0x19FF)
        // ==========================================================
        C2S_ChatSend = 0x1900,

        // ==========================================================
        // Auth / Patch S2C (2100..2199)
        // ==========================================================
        S2C_LoginResult = 2100,
        S2C_UpdateDirective = 2101,

        // ==========================================================
        // Inventory S2C (0x2800..0x28FF)
        // ==========================================================
        S2C_InventorySummary = 0x2801,
        S2C_ActiveSetChanged = 0x2802,
        S2C_InventoryGridResized = 0x2803,
        S2C_InventoryDelta = 0x2804,

        // ==========================================================
        // Ascension Tree S2C (0x2A00..0x2AFF)
        // ==========================================================
        S2C_AscensionTreeVM = 0x2A01,
        S2C_RankResult = 0x2A02,

        // ==========================================================
        // Chat / UI S2C (0x2900..0x29FF)
        // ==========================================================
        S2C_ChatMessage = 0x2900,
        S2C_NameplateUpdate = 0x2921,
    };

    // -----------------------------
    // Header / envelope constants
    // -----------------------------
    inline constexpr std::uint16_t kVersion = 1;

    inline constexpr size_t kHeaderBytes = 8; // u16 kind + u16 version + u32 length
    inline constexpr size_t kHeaderLenOffset = 4; // length starts after kind+version
    inline constexpr std::uint16_t kBadKind_Unknown = 0xFFFF;

    // Hard safety rail: reject oversized payloads at the wire boundary.
    inline constexpr std::uint32_t kMaxBodyBytes = 256u * 1024u;

    inline constexpr bool IsSupportedVersion(std::uint16_t v) noexcept {
        return v == kVersion;
    }

    // -----------------------------
    // Directional kind validation
    // -----------------------------
    inline constexpr bool IsKnownC2S(std::uint16_t k) noexcept {
        switch (static_cast<Kind>(k)) {
        case Kind::C2S_MovementInput:
        case Kind::C2S_TurnIntent:
        case Kind::C2S_RiftStepActivation:
        case Kind::C2S_BasicAttackIntent:
        case Kind::C2S_UseAbility:
        case Kind::C2S_Ping:
        case Kind::C2S_JoinRequest:
        case Kind::C2S_UseInteract:

        // SessionToken is reserved for Beta onward, no use in Alpha
        //case Kind::C2S_SessionToken:
        case Kind::C2S_QuitMsg:

        case Kind::C2S_LoginCredentials:
        case Kind::C2S_RedeemKey:
        case Kind::C2S_SessionResume:

        case Kind::C2S_RequestInventory:
        case Kind::C2S_SwapActiveSet:
        case Kind::C2S_MoveGrid:
        case Kind::C2S_EquipArmor:
        case Kind::C2S_UnequipArmor:
        case Kind::C2S_EquipWeapon:
        case Kind::C2S_UnequipWeapon:
        case Kind::C2S_ResizeGrid:
        case Kind::C2S_SetActiveSet:

        case Kind::C2S_ChatSend:
            return true;
        default:
            return false;
        }
    }

    inline constexpr bool IsKnownS2C(std::uint16_t k) noexcept {
        switch (static_cast<Kind>(k)) {
        case Kind::S2C_Pong:
        case Kind::S2C_JoinSuccess:
        case Kind::S2C_JoinFailed:
        case Kind::S2C_ResourceUpdate:
        case Kind::S2C_ActionAccepted:
        case Kind::S2C_ActionFailed:
        case Kind::S2C_Snapshot:
        case Kind::S2C_RiftStep:
        case Kind::S2C_SpawnEffect:
        case Kind::S2C_NPCQuestGiver:
        case Kind::S2C_NPCInteract:
        case Kind::S2C_EnvironmentInteract:
        case Kind::S2C_LootUpdate:
        case Kind::S2C_TradeUpdate:
        case Kind::S2C_QuestUpdate:

        case Kind::S2C_LoginResult:
        case Kind::S2C_UpdateDirective:

        case Kind::S2C_InventorySummary:
        case Kind::S2C_ActiveSetChanged:
        case Kind::S2C_InventoryGridResized:
        case Kind::S2C_InventoryDelta:

        case Kind::S2C_AscensionTreeVM:
        case Kind::S2C_RankResult:

        case Kind::S2C_ChatMessage:
        case Kind::S2C_NameplateUpdate:
            return true;
        default:
            return false;
        }
    }

    inline constexpr bool IsKnownKind(std::uint16_t k) noexcept {
        return IsKnownC2S(k) || IsKnownS2C(k);
    }

    // -----------------------------
    // Envelope header
    // -----------------------------
    struct Header {
        std::uint16_t kind;    // Wire::Kind underlying value
        std::uint16_t version; // bump on breaking changes
        std::uint32_t length;  // bytes in body (not including header)
    };

    inline void PackHeader(std::vector<std::uint8_t>& out, const Header& h) {
        Wire::PackScalarLE(out, h.kind);
        Wire::PackScalarLE(out, h.version);
        Wire::PackScalarLE(out, h.length);
    }

    inline void PackHeader(std::vector<std::uint8_t>& out,
        Kind kind, std::uint32_t payloadLen, std::uint16_t version = kVersion)
    {
        Header h{ static_cast<std::uint16_t>(kind), version, payloadLen };
        PackHeader(out, h);
    }

    inline bool UnpackHeader(const std::uint8_t* data, size_t& off, size_t max, Header& h) {
        std::uint16_t k = 0, v = 0;
        std::uint32_t L = 0;

        if (!Wire::UnpackScalarLE(data, off, max, k)) return false;
        if (!Wire::UnpackScalarLE(data, off, max, v)) return false;
        if (!Wire::UnpackScalarLE(data, off, max, L)) return false;

        h.kind = k;
        h.version = v;
        h.length = L;
        return true;
    }

    // -----------------------------
    // Envelope reader (enables batching safely)
    // -----------------------------
    inline bool ReadEnvelope(const std::uint8_t* data, size_t len,
        Header& h,
        const std::uint8_t*& body, size_t& bodyLen,
        size_t& consumed)
    {
        body = nullptr;
        bodyLen = 0;
        consumed = 0;

        size_t off = 0;
        if (!UnpackHeader(data, off, len, h)) return false;

        if (h.length > kMaxBodyBytes) return false;
        if (h.length > (len - off)) return false;

        body = data + off;
        bodyLen = static_cast<size_t>(h.length);
        consumed = off + bodyLen;
        return true;
    }


    template<class> inline constexpr bool dependent_false_v = false;

    // -----------------------------
    // Body-only unpack (strict consumption)
    // -----------------------------
    template <class Msg>
    inline bool UnpackBody(const std::uint8_t* body, size_t bodyLen, Msg& m) {
        size_t off = 0;
        const size_t max = bodyLen;

        bool ok = false;

        if constexpr (requires(Msg & mm, const std::uint8_t * d, size_t & o, size_t L) {
            { mm.Unpack(d, o, L) } -> std::convertible_to<bool>;
        }) {
            ok = m.Unpack(body, off, max);
        }
        else if constexpr (requires(Msg & mm, const std::uint8_t * d, size_t & o, size_t L) {
            { rfh_adl_unpack::call(d, o, L, mm) } -> std::convertible_to<bool>;
        }) {
            ok = rfh_adl_unpack::call(body, off, max, m);
        }
        else {
            static_assert(dependent_false_v<Msg>,
                "No body Unpack found. Provide Msg::Unpack(...) or a free "
                "`bool Unpack(const uint8_t*, size_t&, size_t, Msg&)` in the message's namespace.");
            return false;
        }

        if (!ok) return false;
        return off == max;
    }

    // -----------------------------
    // Convenience: single-buffer Unpack (envelope -> body)
    // -----------------------------
    template <class Msg>
    inline bool Unpack(const std::uint8_t* data, size_t len, Msg& m, std::uint16_t* out_ver) {
        Header h{};
        const std::uint8_t* body = nullptr;
        size_t bodyLen = 0;
        size_t consumed = 0;

        if (!ReadEnvelope(data, len, h, body, bodyLen, consumed)) return false;
        if (out_ver) *out_ver = h.version;

        return UnpackBody(body, bodyLen, m);
    }
    // -----------------------------
  // Envelope writer
  // -----------------------------
    inline bool WriteEnvelope(std::vector<std::uint8_t>& out,
        const Header& h,
        const std::uint8_t* body,
        size_t bodyLen)
    {
        // Deterministic rails
        if (bodyLen != static_cast<size_t>(h.length)) return false;
        if (h.length > kMaxBodyBytes) return false;

        out.clear();
        out.reserve(kHeaderBytes + bodyLen);

        PackHeader(out, h);
        if (bodyLen) out.insert(out.end(), body, body + bodyLen);
        return true;
    }

    // Optional: batching multiple envelopes in one buffer
    inline bool AppendEnvelope(std::vector<std::uint8_t>& out,
        const Header& h,
        const std::uint8_t* body,
        size_t bodyLen)
    {
        if (bodyLen != static_cast<size_t>(h.length)) return false;
        if (h.length > kMaxBodyBytes) return false;

        const size_t start = out.size();
        out.reserve(start + kHeaderBytes + bodyLen);

        PackHeader(out, h);
        if (bodyLen) out.insert(out.end(), body, body + bodyLen);
        return true;
    }

} // namespace RiftHandler::Wire
