//#pragma once
//#include <cstdint>
//#include "RFH_Wire_Decode.hpp"
//
//struct EvInput; // fwd (server struct)
//
//namespace RiftHandler {
//    inline bool decode_input_ev(const uint8_t* data, size_t bytes, EvInput& out) {
//        // Map your RFH input payload → server EvInput
//        // If your decoder exposes a typed event, adapt here.
//        RFH_Input tmp{}; // <-- replace with your actual decoded type
//        if (!RFH_decode_input(data, bytes, tmp)) return false; // <-- your decoder function
//        out.id = tmp.entity_id;
//        out.mx = tmp.mx; out.my = tmp.my;
//        out.ax = tmp.ax; out.ay = tmp.ay;
//        out.buttons = tmp.buttons;
//        return true;
//    }
//}