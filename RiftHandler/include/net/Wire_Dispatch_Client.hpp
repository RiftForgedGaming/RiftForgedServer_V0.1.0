// File: RiftHandler/include/net/Wire_Dispatch_Client.hpp
#pragma once

#include <cstdint>
#include <cstddef>

#include "include/net/serialization/rfh_wire_core.hpp"
#include "include/s2c_messages/s2c_messages.hpp"

// Ensure ADL-visible Unpack(...) shims for S2C types are in this TU.
#include "include/net/serialization/client_s2c_unpack_shims.hpp"

namespace RiftClientDispatch {

    struct IHandlers {
        virtual ~IHandlers() = default;

        // ---------------- Core / realtime lane ----------------
        virtual void On(const RiftHandler::S2C::S2C_Pong&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_JoinSuccess&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_JoinFailed&) = 0;

        virtual void On(const RiftHandler::S2C::S2C_ResourceUpdate&) = 0;

        virtual void On(const RiftHandler::S2C::S2C_ActionAccepted&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_ActionFailed&) = 0;

        virtual void On(const RiftHandler::S2C::S2C_Snapshot&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_RiftStep&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_SpawnEffect&) = 0;

        // ---------------- Inventory lane ----------------
        virtual void On(const RiftHandler::S2C::S2C_InventorySummary&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_ActiveSetChanged&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_InventoryGridResized&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_InventoryDelta&) = 0;

        // ---------------- Ascension VM lane ----------------
        // NOTE: Wire kind names are S2C_AscensionTreeVM / S2C_RankResult, but the payload structs are TreeVM / RankResult.
        virtual void On(const RiftHandler::S2C::TreeVM&) = 0;
        virtual void On(const RiftHandler::S2C::RankResult&) = 0;

        // ---------------- Auth / patch lane ----------------
        virtual void On(const RiftHandler::S2C::S2C_LoginResult&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_UpdateDirective&) = 0;

        // ---------------- Chat / UI lane ----------------
        virtual void On(const RiftHandler::S2C::S2C_ChatMessage&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_NameplateUpdate&) = 0;

        // ---------------- World interactions lane ----------------
        virtual void On(const RiftHandler::S2C::S2C_NPCQuestGiver&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_NPCInteract&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_EnvironmentInteract&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_LootUpdate&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_TradeUpdate&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_QuestUpdate&) = 0;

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

        if (!RiftHandler::Wire::IsKnownS2C(hdr.kind)) {
            h.OnUnknown(hdr.kind, hdr.version, hdr.length);
            return false;
        }

        switch (static_cast<Kind>(hdr.kind)) {

            // ---------------- Core / realtime lane ----------------
        case Kind::S2C_Pong: {
            RiftHandler::S2C::S2C_Pong m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_JoinSuccess: {
            RiftHandler::S2C::S2C_JoinSuccess m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_JoinFailed: {
            RiftHandler::S2C::S2C_JoinFailed m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_ResourceUpdate: {
            RiftHandler::S2C::S2C_ResourceUpdate m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_ActionAccepted: {
            RiftHandler::S2C::S2C_ActionAccepted m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_ActionFailed: {
            RiftHandler::S2C::S2C_ActionFailed m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_Snapshot: {
            RiftHandler::S2C::S2C_Snapshot m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_RiftStep: {
            RiftHandler::S2C::S2C_RiftStep m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_SpawnEffect: {
            RiftHandler::S2C::S2C_SpawnEffect m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                  // ---------------- Inventory lane ----------------
        case Kind::S2C_InventorySummary: {
            RiftHandler::S2C::S2C_InventorySummary m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_ActiveSetChanged: {
            RiftHandler::S2C::S2C_ActiveSetChanged m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_InventoryGridResized: {
            RiftHandler::S2C::S2C_InventoryGridResized m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_InventoryDelta: {
            RiftHandler::S2C::S2C_InventoryDelta m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                     // ---------------- Ascension VM lane ----------------
        case Kind::S2C_AscensionTreeVM: {
            RiftHandler::S2C::TreeVM m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_RankResult: {
            RiftHandler::S2C::RankResult m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                 // ---------------- Auth / patch lane ----------------
        case Kind::S2C_LoginResult: {
            RiftHandler::S2C::S2C_LoginResult m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_UpdateDirective: {
            RiftHandler::S2C::S2C_UpdateDirective m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                      // ---------------- Chat / UI lane ----------------
        case Kind::S2C_ChatMessage: {
            RiftHandler::S2C::S2C_ChatMessage m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_NameplateUpdate: {
            RiftHandler::S2C::S2C_NameplateUpdate m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

                                      // ---------------- World interactions lane ----------------
        case Kind::S2C_NPCQuestGiver: {
            RiftHandler::S2C::S2C_NPCQuestGiver m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_NPCInteract: {
            RiftHandler::S2C::S2C_NPCInteract m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_EnvironmentInteract: {
            RiftHandler::S2C::S2C_EnvironmentInteract m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_LootUpdate: {
            RiftHandler::S2C::S2C_LootUpdate m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_TradeUpdate: {
            RiftHandler::S2C::S2C_TradeUpdate m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        case Kind::S2C_QuestUpdate: {
            RiftHandler::S2C::S2C_QuestUpdate m{};
            if (!RiftHandler::Wire::UnpackBody(body, bodyLen, m)) { h.OnBadPacket(hdr.kind); return false; }
            h.On(m);
        } break;

        default:
            // Should be unreachable as long as IsKnownS2C() and this switch stay in sync.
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

} // namespace RiftClientDispatch
