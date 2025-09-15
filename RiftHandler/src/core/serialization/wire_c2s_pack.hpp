//// wire_c2s_pack.hpp
//#pragma once
//#include <vector>
//#include "rfh_wire_core.hpp"
//#include "../c2s_messages/c2s_messages.hpp"
//
//namespace RiftHandler::Wire {
//
//    // pack header + body into `out`
//    inline bool PackEnvelope(std::vector<uint8_t>& out, Kind kind, uint16_t ver,
//        const std::vector<uint8_t>& body) {
//        Header h{ static_cast<uint16_t>(kind), ver, static_cast<uint32_t>(body.size()) };
//        PackHeader(out, h);
//        out.insert(out.end(), body.begin(), body.end());
//        return true;
//    }
//
//    template<class Msg>
//    inline bool PackBody(std::vector<uint8_t>& body, const Msg& m) {
//        // Expect member Serialize(Writer) or free Pack(body, m)
//        if constexpr (requires(const Msg & x, std::vector<uint8_t>&b) { x.Pack(b); }) {
//            const_cast<Msg&>(m).Pack(body);  // your S2C uses free Unpack; C2S can use member Pack
//            return true;
//        }
//        else if constexpr (requires(const Msg & x, std::vector<uint8_t>&b) { Pack(b, x); }) {
//            Pack(body, m);
//            return true;
//        }
//        else {
//            // Minimal fallback: write POD via your Wire::Pack* calls inside Msg::Serialize if you have it
//            return false;
//        }
//    }
//
//    static constexpr uint16_t C2S_VER = 1;
//
//    inline bool Pack(std::vector<uint8_t>& out, const RiftHandler::C2S::InputMessage& m, uint16_t ver = C2S_VER) {
//        std::vector<uint8_t> body; PackBody(body, m); return PackEnvelope(out, Kind::C2S_Input, ver, body);
//    }
//    inline bool Pack(std::vector<uint8_t>& out, const RiftHandler::C2S::RiftStepActivationMsg& m, uint16_t ver = C2S_VER) {
//        std::vector<uint8_t> body; PackBody(body, m); return PackEnvelope(out, Kind::C2S_RiftStepActivation, ver, body);
//    }
//    inline bool Pack(std::vector<uint8_t>& out, const RiftHandler::C2S::BasicAttackIntentMsg& m, uint16_t ver = C2S_VER) {
//        std::vector<uint8_t> body; PackBody(body, m); return PackEnvelope(out, Kind::C2S_BasicAttackIntent, ver, body);
//    }
//    inline bool Pack(std::vector<uint8_t>& out, const RiftHandler::C2S::UseAbilityMsg& m, uint16_t ver = C2S_VER) {
//        std::vector<uint8_t> body; PackBody(body, m); return PackEnvelope(out, Kind::C2S_UseAbility, ver, body);
//    }
//    inline bool Pack(std::vector<uint8_t>& out, const RiftHandler::C2S::InteractMsg& m, uint16_t ver = C2S_VER) {
//        std::vector<uint8_t> body; PackBody(body, m); return PackEnvelope(out, Kind::C2S_UseInteract, ver, body);
//    }
//
//} // namespace Wire
