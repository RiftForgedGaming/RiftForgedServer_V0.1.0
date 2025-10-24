#pragma once
#include <cstdint>
#include <cstddef>

// Wire core (Header/Kind/kVersion + template Unpack/UnpackHeader)
#include "src/core/serialization/rfh_wire_core.hpp"

// C2S message structs
#include "src/core/c2s_messages/c2s_messages.hpp"

// NOTE: Body readers live in server_c2s_unpack_shims.hpp.
// Keep that included in your .cpp TU so ADL finds the Unpack(...) overloads.

namespace RiftServerDispatch {

    struct IHandlers {
        virtual ~IHandlers() = default;

        // Input
        virtual void On(const ::RiftHandler::C2S::MovementInputMsg&) = 0;
        virtual void On(const ::RiftHandler::C2S::TurnIntentMsg&) = 0;

        // Gameplay
        virtual void On(const ::RiftHandler::C2S::RiftStepActivationMsg&) = 0;
        virtual void On(const ::RiftHandler::C2S::BasicAttackIntentMsg&) = 0;
        virtual void On(const ::RiftHandler::C2S::UseAbilityMsg&) = 0;
        virtual void On(const ::RiftHandler::C2S::InteractMsg&) = 0;
		//virtual void On(const ::RiftHandler::C2S::RequestInventory&) = 0;

        // Utility / session
        virtual void On(const ::RiftHandler::C2S::PingMsg&) = 0;
        virtual void On(const ::RiftHandler::C2S::JoinRequestMsg&) = 0;
		virtual void On(const ::RiftHandler::C2S::QuitMsg&) = 0;
        // in IHandlers:
        virtual void On(const ::RiftHandler::C2S::LoginCredentialsMsg&) {}
        virtual void On(const ::RiftHandler::C2S::RedeemKeyMsg&) {}
        virtual void On(const ::RiftHandler::C2S::SessionResumeMsg&) {}

    };

    inline bool DispatchC2S(const uint8_t* data, uint32_t len, IHandlers& h) {
        using namespace RiftHandler;

        if (!data || len < 8) return false;

        // Parse header
        Wire::Header hdr{};
        size_t off = 0;
        if (!Wire::UnpackHeader(data, off, static_cast<size_t>(len), hdr)) return false;
        if (hdr.version != Wire::kVersion) return false;

        const auto kind = static_cast<Wire::Kind>(hdr.kind);

        switch (kind) {
            // -------- Input --------
        case Wire::Kind::C2S_MovementInput: {
            ::RiftHandler::C2S::MovementInputMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }
        case Wire::Kind::C2S_TurnIntent: {
            ::RiftHandler::C2S::TurnIntentMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

                                        // -------- Gameplay --------
        case Wire::Kind::C2S_RiftStepActivation: {
            ::RiftHandler::C2S::RiftStepActivationMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }
        case Wire::Kind::C2S_BasicAttackIntent: {
            ::RiftHandler::C2S::BasicAttackIntentMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }
        case Wire::Kind::C2S_UseAbility: {
            ::RiftHandler::C2S::UseAbilityMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }
        case Wire::Kind::C2S_UseInteract: {
            ::RiftHandler::C2S::InteractMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

                                      // -------- Utility / session --------
        case Wire::Kind::C2S_Ping: {
            ::RiftHandler::C2S::PingMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }
        case Wire::Kind::C2S_JoinRequest: {
            ::RiftHandler::C2S::JoinRequestMsg m{}; uint16_t v{};
            if (!Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

                                         // Unknown kind
        default:
            return false;
        }
    }

} // namespace RiftServerDispatch
