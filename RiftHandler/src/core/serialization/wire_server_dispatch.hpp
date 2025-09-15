//// wire_server_dispatch.hpp
//#pragma once
//#include "rfh_wire_core.hpp"
//#include "../c2s_messages/c2s_messages.hpp"
//using namespace RiftHandler;
//namespace RiftServerDispatch {
//
//    struct IHandlers {
//        virtual ~IHandlers() = default;
//        virtual void On(const RiftHandler::C2S::InputMessage&) = 0;
//        virtual void On(const RiftHandler::C2S::RiftStepActivationMsg&) = 0;
//        virtual void On(const RiftHandler::C2S::BasicAttackIntentMsg&) = 0;
//        virtual void On(const RiftHandler::C2S::UseAbilityMsg&) = 0;
//        virtual void On(const RiftHandler::C2S::InteractMsg&) = 0;
//    };
//
//    inline bool DispatchC2S(const uint8_t* data, size_t len, IHandlers& h) {
//        ::Wire::Header hdr{}; size_t off = 0;
//        if (!::Wire::UnpackHeader(data, off, len, hdr)) return false;
//
//        switch (static_cast<::Wire::Kind>(hdr.kind)) {
//        case ::Wire::Kind::C2S_Input: {
//            RiftHandler::C2S::InputMessage m{}; uint16_t v{};
//            if (!::Wire::Unpack(data, len, m, &v)) return false; h.On(m); return true;
//        }
//        case ::Wire::Kind::C2S_RiftStepActivation: {
//            RiftHandler::C2S::RiftStepActivationMsg m{}; uint16_t v{};
//            if (!::Wire::Unpack(data, len, m, &v)) return false; h.On(m); return true;
//        }
//        case ::Wire::Kind::C2S_BasicAttackIntent: {
//            RiftHandler::C2S::BasicAttackIntentMsg m{}; uint16_t v{};
//            if (!::Wire::Unpack(data, len, m, &v)) return false; h.On(m); return true;
//        }
//        case ::Wire::Kind::C2S_UseAbility: {
//            RiftHandler::C2S::UseAbilityMsg m{}; uint16_t v{};
//            if (!::Wire::Unpack(data, len, m, &v)) return false; h.On(m); return true;
//        }
//        case ::Wire::Kind::C2S_UseInteract: {
//            RiftHandler::C2S::InteractMsg m{}; uint16_t v{};
//            if (!::Wire::Unpack(data, len, m, &v)) return false; h.On(m); return true;
//        }
//        default: return false;
//        }
//    }
//
//} // namespace RiftServerDispatch
