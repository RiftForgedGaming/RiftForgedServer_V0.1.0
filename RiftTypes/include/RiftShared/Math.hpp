#pragma once

namespace RF {

    struct Vec3 {
        float x{ 0 }, y{ 0 }, z{ 0 };
    };

    struct Quaternion {
        float x{ 0 }, y{ 0 }, z{ 0 }, w{ 1 };
    };
    struct Vec2 {
        float x{ 0 }, y{ 0 };
    };
    struct Vec1 {
        float x{ 0 };
    };
    struct Transform {
        float px{}, py{}, pz{};
        float yaw{};
    };
}
