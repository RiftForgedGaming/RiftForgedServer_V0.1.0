// File: RiftTypes/include/RiftShared/Physics/WorldCoords.hpp
#pragma once

#include <cstdint>
#include <cmath>

#include "include/RiftShared/Math.hpp"

namespace RF::Shared::Physics::WorldCoords {

    // Canonical world frame (DX11/LH style):
    // - Left-handed
    // - Y-up
    // - Ground plane is X/Z
    // - Yaw is rotation about +Y
    //
    // Yaw convention (deterministic):
    // - yaw = 0 aligns local +X with world +X
    // - positive yaw rotates local +X toward world +Z  (LH)

    enum class Axis : std::uint8_t { X = 0, Y = 1, Z = 2 };
    enum class Handedness : std::uint8_t { Right = 0, Left = 1 };

    // Canonical settings: Y-up, Left-handed.
    inline constexpr Handedness kHandedness = Handedness::Left;
    inline constexpr Axis kPlanar0 = Axis::X;   // ground-plane axis 0
    inline constexpr Axis kPlanar1 = Axis::Z;   // ground-plane axis 1
    inline constexpr Axis kUpAxis = Axis::Y;   // up axis

    inline constexpr std::uint8_t kPlanar0Index = static_cast<std::uint8_t>(kPlanar0);
    inline constexpr std::uint8_t kPlanar1Index = static_cast<std::uint8_t>(kPlanar1);
    inline constexpr std::uint8_t kUpAxisIndex = static_cast<std::uint8_t>(kUpAxis);

    // Units & tolerances
    inline constexpr float kMetersPerUnit = 1.0f;
    inline constexpr float kGravityMps2 = 9.81f;
    inline constexpr float kEpsilon = 1e-6f;

    // Static self-checks: these must hold if everything is now Y-up LH.
    static_assert(kHandedness == Handedness::Left, "Canonical world must be left-handed.");
    static_assert(kUpAxisIndex == 1, "Canonical world must be Y-up (upAxis=1).");
    static_assert(kPlanar0Index != kPlanar1Index
        && kPlanar0Index != kUpAxisIndex
        && kPlanar1Index != kUpAxisIndex,
        "Canonical axes must be distinct.");

    // Basis vectors (Y-up)
    inline const RF::Vec3 kAxisX{ 1.0f, 0.0f, 0.0f };
    inline const RF::Vec3 kAxisY{ 0.0f, 1.0f, 0.0f };
    inline const RF::Vec3 kAxisZ{ 0.0f, 0.0f, 1.0f };

    // Gravity points down -Y in Y-up world.
    inline const RF::Vec3 kGravity{ 0.0f, -kGravityMps2, 0.0f };

    // Heading on the ground plane for a yaw angle about +Y.
    // LH rule: +yaw turns +X toward +Z.
    inline RF::Vec3 HeadingFromYaw(float yawRad) noexcept {
        const float c = std::cos(yawRad);
        const float s = std::sin(yawRad);
        // (x, y, z) with Y-up -> planar is XZ
        return RF::Vec3{ c, 0.0f, s };
    }

    // Right vector in ground plane given yaw (orthogonal to heading).
    inline RF::Vec3 RightFromYaw(float yawRad) noexcept {
        const float c = std::cos(yawRad);
        const float s = std::sin(yawRad);
        // Right is +90° in LH: (-sin, 0, cos)
        return RF::Vec3{ -s, 0.0f, c };
    }

    // Recover yaw from a ground-plane heading (XZ).
    inline float YawFromHeadingXZ(float hx, float hz) noexcept {
        // atan2(z, x) matches HeadingFromYaw’s (cos, sin)
        return std::atan2(hz, hx);
    }

    // Magnitude on the ground plane (XZ).
    inline float PlanarMagXZ(float x, float z) noexcept {
        return std::sqrt((x * x) + (z * z));
    }

    inline bool NearlyZero(float v, float eps = kEpsilon) noexcept {
        return std::fabs(v) <= eps;
    }

} // namespace RF::Shared::Physics::WorldCoords
