#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <cmath>
#include <cstdint>
#include <algorithm>

// Canonical message layouts live in RiftHandler. Include them so we bind explicitly.
#include "include/c2s_messages/c2s_messages.hpp"

namespace RF::RfhExtract {

    // ----------------- fixed buffer string helpers -----------------
    template<size_t N>
    static inline std::string_view sv_trim_nul_(const std::array<char, N>& a) {
        size_t len = 0;
        while (len < N && a[len] != '\0') ++len;
        return std::string_view(a.data(), len);
    }

    static inline std::string_view as_sv_(const std::string& s) { return std::string_view(s); }
    static inline std::string_view as_sv_(std::string_view s) { return s; }

    template<class T>
    static inline std::string_view as_sv_(const T& v) {
        if constexpr (requires { v.data(); v.size(); }) {
            return std::string_view(v.data(), v.size());
        }
        else {
            return {};
        }
    }

    // ----------------- JOIN NAME (canonical for your JoinRequestMsg) -----------------
    static inline std::string_view join_name(const ::RiftHandler::C2S::C2S_JoinRequestMsg& m) {
        // Your struct has: std::array<char,32> username
        return sv_trim_nul_(m.username);
    }
    static inline std::string_view join_name(const ::RiftHandler::C2S::C2S_JoinRequestMsg* m) {
        return m ? join_name(*m) : std::string_view{};
    }

    // ----------------- MOVEMENT (canonical) -----------------
    static inline void movement_xy_mag(const ::RiftHandler::C2S::C2S_MovementInputMsg& m,
        float& x, float& y, float& mag)
    {
        // Canon: ground plane is XZ, Y is up. Preserve old callsite meaning: (x,y) where y maps to Z.
        x = (float)m.local_direction_intent.x;
        y = (float)m.local_direction_intent.z;
        mag = std::sqrt(x * x + y * y);

        // Optional: clamp if you want deterministic bounds even if client sends garbage.
        // mag = std::clamp(mag, 0.0f, 1.0f);
    }

    static inline void movement_xy_mag(const ::RiftHandler::C2S::C2S_MovementInputMsg* m,
        float& x, float& y, float& mag)
    {
        if (!m) { x = 0.f; y = 0.f; mag = 0.f; return; }
        movement_xy_mag(*m, x, y, mag);
    }

    // ----------------- TURN (canonical) -----------------
    static inline float yaw_delta(const ::RiftHandler::C2S::C2S_TurnIntentMsg& m) {
        // Your message calls it "turn_delta_degrees". Your server Transform yaw is used as radians.
        constexpr float kDeg2Rad = 3.14159265358979323846f / 180.0f;
        return (float)m.turn_delta_degrees * kDeg2Rad;
    }

    static inline float yaw_delta(const ::RiftHandler::C2S::C2S_TurnIntentMsg* m) {
        return m ? yaw_delta(*m) : 0.0f;
    }

    // ----------------- BAN ALL OTHER LAYOUTS -----------------
    template<class M>
    static void movement_xy_mag(const M&, float&, float&, float&) = delete;

    template<class M>
    static float yaw_delta(const M&) = delete;

    template<class M>
    static std::string_view join_name(const M&) = delete;

} // namespace RF::RfhExtract
