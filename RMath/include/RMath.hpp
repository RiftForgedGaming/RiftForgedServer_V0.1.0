#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>

namespace RMath {

    struct alignas(16) RVec2 {
        float x, y;
        RVec2() = default;
        constexpr RVec2(float x_, float y_) : x(x_), y(y_) {}
    };

    struct alignas(16) RVec3 {
        float x, y, z;
        float _pad; // Enforces 16-byte stride for SIMD/HLSL

        RVec3() = default;
        constexpr RVec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_), _pad(0.0f) {}
    };

    struct alignas(16) RVec4 {
        float x, y, z, w;
        RVec4() = default;
        constexpr RVec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    };

    struct alignas(16) RQuat {
        float x, y, z, w; // Internal xyzw storage

        RQuat() = default;
        constexpr RQuat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

        static RQuat Identity();
        static RQuat FromAxisAngle(const RVec3& axis, float angle_rad);
        static RQuat FromEulerXYZ(float rx, float ry, float rz);
        static RQuat LookAt(const RVec3& direction, const RVec3& up);

        RQuat Normalized() const;
        RQuat operator*(const RQuat& rhs) const;
    };

    struct alignas(16) RMat4 {
        float m[16]; // Column-major

        inline float& at(int row, int col) { return m[col * 4 + row]; }
        inline float  at(int row, int col) const { return m[col * 4 + row]; }

        // Core Accessors
        RVec3 Forward() const { return { m[8], m[9], m[10] }; }
        RVec3 Up()      const { return { m[4], m[5], m[6] }; }
        RVec3 Right()   const { return { m[0], m[1], m[2] }; }
        RVec3 Translation() const { return { m[12], m[13], m[14] }; }

        // Static Builders
        static RMat4 Identity();
        static RMat4 Translation(const RVec3& t);
        static RMat4 Rotation(const RQuat& q);
        static RMat4 Scale(const RVec3& s);
        static RMat4 FromTRS(const RVec3& t, const RQuat& r, const RVec3& s);
        static RMat4 PerspectiveFovRH_ZO(float fovY, float aspect, float zNear, float zFar);
        static RMat4 LookAtRH(const RVec3& eye, const RVec3& target, const RVec3& up);

        // Ops
        RMat4 operator*(const RMat4& rhs) const;
        RMat4 Inversed() const;
        RMat4 Transposed() const;

        RVec3 TransformPoint(const RVec3& p) const;
        RVec3 TransformVector(const RVec3& v) const;

        static inline RMat4 FromQuat(const RQuat& q) { return Rotation(q); }
    };

    // Global Math Utils
    inline float Dot(const RVec3& a, const RVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline RVec3 Cross(const RVec3& a, const RVec3& b) {
        return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    }
    inline float LengthSq(const RVec3& v) { return Dot(v, v); }
    inline float Length(const RVec3& v) { return std::sqrt(LengthSq(v)); }
    inline RVec3 Normalize(const RVec3& v) {
        float l = Length(v);
        return (l > 1e-7f) ? RVec3(v.x / l, v.y / l, v.z / l) : RVec3(0, 0, 0);
    }
    // -----------------------
    // Deterministic Operators (Moved inside RMath for global ADL)
    // -----------------------
    inline RVec3 operator+(const RVec3& a, const RVec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    inline RVec3 operator-(const RVec3& a, const RVec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline RVec3 operator*(const RVec3& v, float s) { return { v.x * s, v.y * s, v.z * s }; }
    inline RVec3 operator*(float s, const RVec3& v) { return { v.x * s, v.y * s, v.z * s }; }
} // namespace RMath