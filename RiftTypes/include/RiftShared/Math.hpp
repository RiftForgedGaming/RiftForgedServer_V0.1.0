#pragma once
#include "include/RMath.hpp"
#include <cmath>

namespace RF {

    using Vec2 = RMath::RVec2;
    using Vec3 = RMath::RVec3;
    using Vec4 = RMath::RVec4;
    using Quaternion = RMath::RQuat;
    using Mat4 = RMath::RMat4;

    struct Vec1 {
        float x{ 0 };
    };

    /**
     * @brief Specialized Transform for RiftForged state representation.
     */
    struct Transform {
        float px{ 0.0f }, py{ 0.0f }, pz{ 0.0f };
        float yaw{ 0.0f };

        Transform() = default;

        Transform(const Vec3& pos, const Quaternion& q)
            : px(pos.x), py(pos.y), pz(pos.z)
        {
            RMath::RMat4 m = RMath::RMat4::FromQuat(q);
            RMath::RVec3 fwd = m.Forward();
            yaw = std::atan2(fwd.x, fwd.z);
        }

        inline RMath::RVec3 GetPosition() const { return { px, py, pz }; }
        inline RMath::RVec3 GetForward()  const { return { std::sin(yaw), 0.0f, std::cos(yaw) }; }
        inline RMath::RQuat GetRotation() const { return RMath::RQuat::FromAxisAngle({ 0.0f, 1.0f, 0.0f }, yaw); }

        inline RMath::RMat4 ToMat4() const {
            return RMath::RMat4::FromTRS(GetPosition(), GetRotation(), { 1.0f, 1.0f, 1.0f });
        }
    };

    /* --- OPERATOR OVERLOADS FOR RF::Vec3 --- */
    // These resolve the C2676 errors by making operators visible in the RF namespace

    /* --- ARCHITECTURAL FORWARDING FUNCTIONS --- */

    static inline float VLen(const RF::Vec3& v) { return RMath::Length(v); }
    static inline float VLenSq(const RF::Vec3& v) { return RMath::LengthSq(v); }
    static inline RF::Vec3 VAdd(const RF::Vec3& a, const RF::Vec3& b) { return a + b; }
    static inline RF::Vec3 VSub(const RF::Vec3& a, const RF::Vec3& b) { return a - b; }
    static inline RF::Vec3 VMul(const RF::Vec3& v, float s) { return v * s; }
    static inline RF::Vec3 VNormalize(const RF::Vec3& v) { return RMath::Normalize(v); }

} // namespace RF