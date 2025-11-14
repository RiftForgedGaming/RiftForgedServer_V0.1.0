#pragma once
#include <cstdint>
#include <cstring>

namespace RMath {

    // =======================
    // Conventions (contract)
    // =======================
    // - float-only
    // - Column-major matrices (m[col*4 + row])
    // - Column vectors
    // - Transform rule: v' = M * v
    // - All angles are radians
    // - Clip depth: 0..1 variants are suffixed *_ZO (DX-style)
    // - Right-handed vs left-handed encoded in function name suffix: RH / LH
    // - Layout is memcpy-compatible with HLSL `column_major float4x4`

    // -----------------------
    // Basic vector types
    // -----------------------
    struct RVec2 {
        float x, y;
        RVec2() = default;
        constexpr RVec2(float x_, float y_) : x(x_), y(y_) {}
    };

    struct RVec3 {
        float x, y, z;
        RVec3() = default;
        constexpr RVec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    };

    struct RVec4 {
        float x, y, z, w;
        RVec4() = default;
        constexpr RVec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    };

    // -----------------------
    // Quaternion (xyzw)
    // -----------------------
    struct RQuat {
        float x, y, z, w;
        RQuat() = default;
        constexpr RQuat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

        static RQuat Identity();
        static RQuat FromAxisAngle(const RVec3& axis_unit, float angle_rad);
        static RQuat FromEulerXYZ(float rx, float ry, float rz); // rotate X then Y then Z
        RQuat Normalized() const;

        // Multiplication composes rotations: q_total = q_b * q_a (apply a, then b)
        RQuat operator*(const RQuat& rhs) const;
    };

    // -----------------------
    // 4x4 Matrix (column-major)
    // -----------------------
    struct RMat4 {
        // m[col*4 + row]
        float m[16];

        // Accessors
        inline float& at(int row, int col) { return m[col * 4 + row]; }
        inline float  at(int row, int col) const { return m[col * 4 + row]; }

        // Raw pointer for interop (memcpy into constant buffers)
        inline const float* data() const { return m; }
        inline float* data() { return m; }

        // Builders
        static RMat4 Identity();
        static RMat4 Translation(const RVec3& t);
        static RMat4 Scale(const RVec3& s);
        static RMat4 Rotation(const RQuat& q);
        static RMat4 FromTRS(const RVec3& t, const RQuat& r, const RVec3& s);

        // Camera/projection (choose ONE convention across your engine)
        // Right-handed view, depth 0..1:
        static RMat4 LookAtRH(const RVec3& eye, const RVec3& target, const RVec3& up_unit);
        static RMat4 PerspectiveFovRH_ZO(float fovY_rad, float aspect, float zNear, float zFar);
        static RMat4 OrthoRH_ZO(float left, float right, float bottom, float top, float zNear, float zFar);

        // Left-handed variants (if you truly need them at boundaries)
        static RMat4 LookAtLH(const RVec3& eye, const RVec3& target, const RVec3& up_unit);
        static RMat4 PerspectiveFovLH_ZO(float fovY_rad, float aspect, float zNear, float zFar);
        static RMat4 OrthoLH_ZO(float left, float right, float bottom, float top, float zNear, float zFar);

        // Ops
        RMat4  operator*(const RMat4& rhs) const;
        RMat4& operator*=(const RMat4& rhs);

        // Utilities
        RMat4  Transposed() const;
        float  Determinant() const;
        RMat4  Inversed() const; // Affine-safe but should handle general 4x4 in implementation

        // Transform helpers
        RVec3 TransformPoint(const RVec3& p) const;   // assumes w=1, divides by w
        RVec3 TransformVector(const RVec3& v) const;  // assumes w=0, no divide
        RVec4 Transform(const RVec4& v) const;        // raw 4D
    };

    // -----------------------
    // Free functions (optional sugar)
    // -----------------------
    inline RVec3 operator+(const RVec3& a, const RVec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    inline RVec3 operator-(const RVec3& a, const RVec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline RVec3 operator*(const RVec3& v, float s) { return { v.x * s, v.y * s, v.z * s }; }
    inline RVec3 operator*(float s, const RVec3& v) { return { v.x * s, v.y * s, v.z * s }; }

    float   Dot(const RVec3& a, const RVec3& b);
    RVec3   Cross(const RVec3& a, const RVec3& b);
    float   Length(const RVec3& v);
    RVec3   Normalize(const RVec3& v);

} // namespace RMath
