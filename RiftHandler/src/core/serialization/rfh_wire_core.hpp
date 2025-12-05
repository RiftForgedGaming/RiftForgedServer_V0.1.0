#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <type_traits>
#include <concepts>
#include "include/RiftShared/Ids.hpp"
#include "rfh_wire_endian_and_serializers.hpp"  // ::Wire::PackScalarLE / ::Wire::UnpackScalarLE

// ---------- ADL helper (GLOBAL namespace, not inside RiftHandler::Wire) ----------
namespace rfh_adl_unpack {
    template<class Msg>
    inline auto call(const uint8_t* d, size_t& o, size_t L, Msg& m)
        -> decltype(Unpack(d, o, L, m))   // participates only if a matching FREE Unpack(...) exists via ADL
    {
        return Unpack(d, o, L, m);
    }
}

namespace RiftHandler::Wire {

    // -----------------------------
    // Packet kind IDs (extend as needed)
    // -----------------------------
    enum class Kind : uint16_t {
        S2C_Pong = 10,
        S2C_JoinSuccess = 11,
        S2C_JoinFailed = 12,
        S2C_ResourceUpdate = 13,
        S2C_BasicAttackFailed = 14,
        S2C_RiftStepFailed = 15,
        S2C_AbilityFailed = 16,
        S2C_EntityStateUpdate = 17,
        S2C_RiftStepInitiated = 18,
        S2C_Snapshot = 19,
        S2C_Effect = 20,

        S2C_ActionAccepted = 21,
        S2C_ActionFailed = 22,
        S2C_RiftStep = 23,
        S2C_SpawnEffect = 24,
        S2C_NPCQuestGiver = 25,
        S2C_NPCInteract = 26,
        S2C_EnvironmentInteract = 27,
        S2C_LootUpdate = 28,
        S2C_TradeUpdate = 29,
        S2C_QuestUpdate = 30,
        S2C_InventorySummary = 0x2801,
        S2C_ActiveSetChanged = 0x2802,
        S2C_ProgressHUD = 0x2810,
        S2C_AuthFailed = 0x2205,
        S2C_LoginResult = 2100,  // ok/err + session + user/char
        S2C_UpdateDirective = 2101,  // target version + zip url + sha256 + size
		S2C_ChatMessage = 0x2900,  // channel + from + text
        S2C_NameplateUpdate = 0x2921,

        // --- C2S (keep your existing values as-is) ---
        C2S_MovementInput = 1000,
        C2S_TurnIntent = 1001,
        C2S_RiftStepActivation = 1002,
        C2S_BasicAttackIntent = 1003,
        C2S_UseAbility = 1004,
        C2S_Ping = 1005,
        C2S_JoinRequest = 1006,
        C2S_Input = 1010,
        C2S_UseInteract = 1014,
        C2S_RequestInventory = 0x1801,
        C2S_SwapActiveSet = 0x1802,
        S2C_InventoryGridResized = 0x2803,
        S2C_InventoryDelta = 0x2804,

        // rfh_wire_core.hpp  (enum class Kind : uint16_t)
        C2S_SetActiveLoadout = 0x1803,
        C2S_ClientHello = 0x1804,
        C2S_SessionToken = 0x1205,
        C2S_QuitMsg = 0x1206,
        C2S_LoginCredentials = 1100,  // encrypted; email+password (+clientVersion, channel, platform)
        C2S_RedeemKey = 1101,  // encrypted; code (optional step if no access)
        C2S_SessionResume = 1102,  // encrypted; 16B session guid (launcher reconnect)
        C2S_ChatSend = 0x1900,
        // add near other 0x180x kinds
        C2S_MoveGrid = 0x1804,
        C2S_EquipArmor = 0x1805,
        C2S_UnequipArmor = 0x1806,
        C2S_EquipWeapon = 0x1807,
        C2S_UnequipWeapon = 0x1808,
        C2S_ResizeGrid = 0x1809,
        C2S_SetActiveSet = 0x180A,

    };

    struct Header {
        uint16_t kind;    // Wire::Kind
        uint16_t version; // bump on breaking changes
        uint32_t length;  // bytes in body (not including header)
    };

    inline constexpr uint16_t kVersion = 1;

    // --- keep this earlier ---
    inline bool PackHeader(std::vector<uint8_t>& out, const Header& h) {
        Wire::PackScalarLE(out, h.kind);
        Wire::PackScalarLE(out, h.version);
        Wire::PackScalarLE(out, h.length);
        return true;
    }

    // --- add this BELOW the above function ---
    inline void PackHeader(std::vector<uint8_t>& out,
        Kind kind, uint32_t payloadLen, uint16_t version) {
        Header h{ static_cast<uint16_t>(kind), version, payloadLen };
        PackHeader(out, h);
    }

    inline bool UnpackHeader(const uint8_t* data, size_t& off, size_t max, Header& h) {
        uint16_t k = 0, v = 0; uint32_t L = 0;
        if (!Wire::UnpackScalarLE(data, off, max, k)) return false;
        if (!Wire::UnpackScalarLE(data, off, max, v)) return false;
        if (!Wire::UnpackScalarLE(data, off, max, L)) return false;
        h.kind = k; h.version = v; h.length = L;
        return true;
    }

    template<class> inline constexpr bool dependent_false_v = false;

    // Generic Unpack (envelope -> body)
    template <class Msg>
    inline bool Unpack(const uint8_t* data, size_t len, Msg& m, uint16_t* out_ver) {
        Header h{}; size_t off = 0;
        if (!UnpackHeader(data, off, len, h)) return false;
        if (out_ver) *out_ver = h.version;
        if (h.length > len - off) return false; // basic truncation guard

        // 1) Prefer member Msg::Unpack(const uint8_t*, size_t& off, size_t max)
        if constexpr (requires(Msg & mm, const uint8_t * d, size_t & o, size_t L) {
            { mm.Unpack(d, o, L) } -> std::convertible_to<bool>;
        }) {
            return m.Unpack(data, off, len);
        }
        // 2) Else use FREE Unpack found via ADL in the message's namespace
        else if constexpr (requires(Msg & mm, const uint8_t * d, size_t & o, size_t L) {
            { rfh_adl_unpack::call(d, o, L, mm) } -> std::convertible_to<bool>;
        }) {
            return rfh_adl_unpack::call(data, off, len, m);
        }
        else {
            static_assert(dependent_false_v<Msg>,
                "No body Unpack found. Provide Msg::Unpack(...) or a free "
                "`bool Unpack(const uint8_t*, size_t&, size_t, Msg&)` in the message's namespace.");
            return false;
        }
    }

} // namespace RiftHandler::Wire
