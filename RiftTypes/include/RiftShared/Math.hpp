// File: RiftTypes/include/RiftShared/Math.hpp

#pragma once
#include <cmath>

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
    // Small vec ops
    static inline float VLen(const RF::Vec3& v) {
        return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    }
    static inline RF::Vec3 VAdd(const RF::Vec3& a, const RF::Vec3& b) {
        return RF::Vec3{ a.x + b.x, a.y + b.y, a.z + b.z };
    }
    static inline RF::Vec3 VSub(const RF::Vec3& a, const RF::Vec3& b) {
        return RF::Vec3{ a.x - b.x, a.y - b.y, a.z - b.z };
    }
    static inline RF::Vec3 VMul(const RF::Vec3& v, float s) {
        return RF::Vec3{ v.x * s, v.y * s, v.z * s };
    }
}
