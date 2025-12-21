#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <cmath>

namespace RF::RfhExtract {

    template <class T>
    static std::string_view as_sv_(const T& v) {
        if constexpr (std::is_same_v<T, std::string>) {
            return std::string_view(v);
        }
        else if constexpr (std::is_same_v<T, std::string_view>) {
            return v;
        }
        else if constexpr (requires { v.data(); v.size(); }) {
            return std::string_view(v.data(), v.size());
        }
        else {
            return {};
        }
    }

    template <class M>
    static std::string_view join_name(const M& m) {
        if constexpr (requires { m.player_name; }) return as_sv_(m.player_name);
        else if constexpr (requires { m.playerName; }) return as_sv_(m.playerName);
        else if constexpr (requires { m.name; }) return as_sv_(m.name);
        else if constexpr (requires { m.username; }) return as_sv_(m.username);
        else return {};
    }

    template <class M>
    static void movement_xy_mag(const M& m, float& x, float& y, float& mag) {
        x = 0.0f; y = 0.0f; mag = 0.0f;

        if constexpr (requires { m.move_x; m.move_y; }) { x = (float)m.move_x; y = (float)m.move_y; }
        else if constexpr (requires { m.x; m.y; }) { x = (float)m.x;      y = (float)m.y; }
        else if constexpr (requires { m.move.x; m.move.y; }) { x = (float)m.move.x; y = (float)m.move.y; }
        else if constexpr (requires { m.dir.x; m.dir.y; }) { x = (float)m.dir.x;  y = (float)m.dir.y; }

        if constexpr (requires { m.mag; }) mag = (float)m.mag;
        else if constexpr (requires { m.move_mag; }) mag = (float)m.move_mag;
        else mag = std::sqrt(x * x + y * y);
    }

    template <class M>
    static float yaw_delta(const M& m) {
        if constexpr (requires { m.yaw_delta; }) return (float)m.yaw_delta;
        else if constexpr (requires { m.dyaw; }) return (float)m.dyaw;
        else if constexpr (requires { m.yaw; }) return (float)m.yaw;
        else return 0.0f;
    }

    template <class M, class AbilityID>
    static AbilityID ability_id(const M& m) {
        if constexpr (requires { m.ability; }) return (AbilityID)m.ability;
        else if constexpr (requires { m.abilityId; }) return (AbilityID)m.abilityId;
        else if constexpr (requires { m.ability_id; }) return (AbilityID)m.ability_id;
        else return (AbilityID)0;
    }

    template <class M>
    static std::string weapon_class(const M& m) {
        if constexpr (requires { m.weaponClass; }) return std::string(as_sv_(m.weaponClass));
        else if constexpr (requires { m.weapon_class; }) return std::string(as_sv_(m.weapon_class));
        else if constexpr (requires { m.weapon; }) return std::string(as_sv_(m.weapon));
        else return "All";
    }

} // namespace RF::RfhExtract
