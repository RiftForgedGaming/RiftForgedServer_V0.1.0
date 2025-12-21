// File: RiftHandler/include/net/Wire_Dispatch_Server.hpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "include/net/rfh_wire_pack.hpp"

// Message defs + ADL-visible Unpack(...) shims for C2S types
#include "include/c2s_messages/c2s_messages.hpp"
#include "include/net/serialization/server_c2s_unpack_shims.hpp"

namespace RiftServerDispatch {

    struct IHandlers {
        virtual ~IHandlers() = default;

        // ---------------- Realtime lane ----------------
        virtual void On(const RiftHandler::C2S::C2S_PingMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_JoinRequestMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_MovementInputMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_TurnIntentMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_BasicAttackIntentMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_UseAbilityMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_RiftStepActivationMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_InteractMsg&) = 0;

        // ---------------- Session / launcher lane ----------------
        virtual void On(const RiftHandler::C2S::C2S_QuitMsg&) = 0;

        // SessionTokenMsg is Beta onward, not used in Alpha.
        // virtual void On(const RiftHandler::C2S::SessionTokenMsg&) = 0;

        // ---------------- Auth / meta lane ----------------
        virtual void On(const RiftHandler::C2S::C2S_LoginCredentialsMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_RedeemKeyMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_SessionResumeMsg&) = 0;

        // ---------------- Inventory / UI lane ----------------
        virtual void On(const RiftHandler::C2S::C2S_RequestInventory&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_SwapActiveSet&) = 0;

        virtual void On(const RiftHandler::C2S::C2S_MoveGridMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_EquipArmorMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_UnequipArmorMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_EquipWeaponMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_UnequipWeaponMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_ResizeGridMsg&) = 0;
        virtual void On(const RiftHandler::C2S::C2S_SetActiveSetMsg&) = 0;

        // ---------------- Chat lane ----------------
        virtual void On(const RiftHandler::C2S::C2S_ChatSendMsg&) = 0;

        // ---------------- Diagnostics ----------------
        virtual void OnUnhandled(std::uint16_t /*kind*/, std::uint16_t /*version*/, std::uint32_t /*length*/) {}
        virtual void OnUnknown(std::uint16_t /*kind*/, std::uint16_t /*version*/, std::uint32_t /*length*/) {}
        virtual void OnBadPacket(std::uint16_t /*kind*/) {}
    };

    inline bool DispatchOne(IHandlers& h, const std::uint8_t* data, size_t len, size_t& consumed) {
        using RiftHandler::Wire::Header;
        using RiftHandler::Wire::Kind;

        Header hdr{};
        const std::uint8_t* body = nullptr;
        size_t bodyLen = 0;

        if (!RiftHandler::Wire::ReadEnvelope(data, len, hdr, body, bodyLen, consumed)) {
            h.OnBadPacket(RiftHandler::Wire::kBadKind_Unknown);
            return false;
        }

        if (!RiftHandler::Wire::IsSupportedVersion(hdr.version)) {
            h.OnUnknown(hdr.kind, hdr.version, hdr.length);
            return false;
        }

        // Server expects ONLY C2S kinds
        if (!RiftHandler::Wire::IsKnownC2S(hdr.kind)) {
            h.OnUnknown(hdr.kind, hdr.version, hdr.length);
            return false;
        }

        switch (static_cast<Kind>(hdr.kind)) {

            // ---------------- Realtime lane ----------------
        case Kind::C2S_Ping: {
            RiftHandler::C2S::C2S_PingMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_JoinRequest: {
            RiftHandler::C2S::C2S_JoinRequestMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_MovementInput: {
            RiftHandler::C2S::C2S_MovementInputMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_TurnIntent: {
            RiftHandler::C2S::C2S_TurnIntentMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_BasicAttackIntent: {
            RiftHandler::C2S::C2S_BasicAttackIntentMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_UseAbility: {
            RiftHandler::C2S::C2S_UseAbilityMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_RiftStepActivation: {
            RiftHandler::C2S::C2S_RiftStepActivationMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_UseInteract: {
            RiftHandler::C2S::C2S_InteractMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                  // ---------------- Session / launcher lane ----------------
        case Kind::C2S_QuitMsg: {
            RiftHandler::C2S::C2S_QuitMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        //Commented out for Alpha, only use in Beta
        //case Kind::C2S_SessionToken:
        //    // These are declared in Wire::Kind but you have no corresponding message structs posted.
        //    // Deterministic behavior: treat as "unhandled known kind" until you add structs + shims.
        //    h.OnUnhandled(hdr.kind, hdr.version, hdr.length);
        //    return false;

            // ---------------- Auth / meta lane ----------------
        case Kind::C2S_LoginCredentials: {
            RiftHandler::C2S::C2S_LoginCredentialsMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_RedeemKey: {
            RiftHandler::C2S::C2S_RedeemKeyMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_SessionResume: {
            RiftHandler::C2S::C2S_SessionResumeMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                    // ---------------- Inventory / UI lane ----------------
        case Kind::C2S_RequestInventory: {
            RiftHandler::C2S::C2S_RequestInventory m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_SwapActiveSet: {
            RiftHandler::C2S::C2S_SwapActiveSet m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_MoveGrid: {
            RiftHandler::C2S::C2S_MoveGridMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_EquipArmor: {
            RiftHandler::C2S::C2S_EquipArmorMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_UnequipArmor: {
            RiftHandler::C2S::C2S_UnequipArmorMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_EquipWeapon: {
            RiftHandler::C2S::C2S_EquipWeaponMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_UnequipWeapon: {
            RiftHandler::C2S::C2S_UnequipWeaponMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_ResizeGrid: {
            RiftHandler::C2S::C2S_ResizeGridMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::C2S_SetActiveSet: {
            RiftHandler::C2S::C2S_SetActiveSetMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                   // ---------------- Chat lane ----------------
        case Kind::C2S_ChatSend: {
            RiftHandler::C2S::C2S_ChatSendMsg m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        default:
            // Should be unreachable as long as IsKnownC2S and this switch stay aligned.
            h.OnUnhandled(hdr.kind, hdr.version, hdr.length);
            return false;
        }

        return true;
    }

    inline bool DispatchAll(IHandlers& h, const std::uint8_t* data, size_t len) {
        size_t off = 0;
        while (off < len) {
            size_t consumedLocal = 0;
            if (!DispatchOne(h, data + off, len - off, consumedLocal)) return false;
            if (consumedLocal == 0) return false; // hard rail against infinite loop
            off += consumedLocal;
        }
        return true;
    }

} // namespace RiftServerDispatch
