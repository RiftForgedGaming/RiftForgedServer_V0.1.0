// RMath.cpp
#include "pch.h"
#include "include/RMath.hpp"

// GLM config: radians + 0..1 depth; use RH builders explicitly.
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_INLINE

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>  // lookAtRH, perspectiveRH_ZO
#include <glm/gtc/quaternion.hpp>        // quat, angleAxis, eulerAngleXYZ, normalize

namespace RMath {

    // ---------- helpers ----------
    static inline glm::mat4 to_glm(const RMat4& m) {
        glm::mat4 g;
        std::memcpy(glm::value_ptr(g), m.m, sizeof(m.m));
        return g;
    }
    static inline RMat4 from_glm(const glm::mat4& g) {
        RMat4 m{};
        std::memcpy(m.m, glm::value_ptr(g), sizeof(m.m));
        return m;
    }
    static inline glm::vec3 to_glm(const RVec3& v) { return glm::vec3(v.x, v.y, v.z); }
    static inline glm::vec4 to_glm(const RVec4& v) { return glm::vec4(v.x, v.y, v.z, v.w); }
    static inline RVec3 from_glm(const glm::vec3& v) { return RVec3{ v.x, v.y, v.z }; }
    static inline RVec4 from_glm(const glm::vec4& v) { return RVec4{ v.x, v.y, v.z, v.w }; }
    static inline glm::quat to_glm(const RQuat& q) { return glm::quat(q.w, q.x, q.y, q.z); } // glm stores (w, x, y, z)
    static inline RQuat from_glm(const glm::quat& q) { return RQuat{ q.x, q.y, q.z, q.w }; }

    // ---------- RQuat ----------
    RQuat RQuat::Identity() { return RQuat{ 0.f, 0.f, 0.f, 1.f }; }

    RQuat RQuat::FromAxisAngle(const RVec3& axis_unit, float angle_rad) {
        glm::quat q = glm::angleAxis(angle_rad, glm::normalize(to_glm(axis_unit)));
        return from_glm(q);
    }

    RQuat RQuat::FromEulerXYZ(float rx, float ry, float rz) {
        // Apply X, then Y, then Z  → q = qz * qy * qx
        // (Because composing rotations: q_total = q_b * q_a applies a then b)
        glm::quat qx = glm::angleAxis(rx, glm::vec3(1.f, 0.f, 0.f));
        glm::quat qy = glm::angleAxis(ry, glm::vec3(0.f, 1.f, 0.f));
        glm::quat qz = glm::angleAxis(rz, glm::vec3(0.f, 0.f, 1.f));
        glm::quat q = qz * qy * qx;
        return from_glm(glm::normalize(q));
    }


    RQuat RQuat::Normalized() const {
        return from_glm(glm::normalize(to_glm(*this)));
    }

    RQuat RQuat::operator*(const RQuat& rhs) const {
        glm::quat a = to_glm(*this);
        glm::quat b = to_glm(rhs);
        return from_glm(a * b);
    }

    // ---------- RMat4 builders ----------
    RMat4 RMat4::Identity() {
        return from_glm(glm::mat4(1.0f));
    }

    RMat4 RMat4::Translation(const RVec3& t) {
        glm::mat4 M(1.0f);
        M = glm::translate(M, to_glm(t));
        return from_glm(M);
    }

    RMat4 RMat4::Scale(const RVec3& s) {
        glm::mat4 M(1.0f);
        M = glm::scale(M, to_glm(s));
        return from_glm(M);
    }

    RMat4 RMat4::Rotation(const RQuat& q) {
        glm::mat4 M = glm::mat4_cast(to_glm(q));
        return from_glm(M);
    }

    RMat4 RMat4::FromTRS(const RVec3& t, const RQuat& r, const RVec3& s) {
        glm::mat4 T = glm::translate(glm::mat4(1.0f), to_glm(t));
        glm::mat4 R = glm::mat4_cast(to_glm(r));
        glm::mat4 S = glm::scale(glm::mat4(1.0f), to_glm(s));
        return from_glm(T * R * S);
    }

    // RH, depth 0..1
    RMat4 RMat4::LookAtRH(const RVec3& eye, const RVec3& target, const RVec3& up_unit) {
        return from_glm(glm::lookAtRH(to_glm(eye), to_glm(target), glm::normalize(to_glm(up_unit))));
    }
    RMat4 RMat4::PerspectiveFovRH_ZO(float fovY_rad, float aspect, float zNear, float zFar) {
        return from_glm(glm::perspectiveRH_ZO(fovY_rad, aspect, zNear, zFar));
    }
    // LH/Z0 variants if you add later; not needed for the current tests.
    // --- Left-handed camera/projection (depth 0..1) ---
// Try GLM's LH_ZO first; if not available, fall back to manual builders.

    RMat4 RMat4::LookAtLH(const RVec3& eye, const RVec3& target, const RVec3& up_unit) {
#if defined(GLM_VERSION) // use GLM if present
        return from_glm(glm::lookAtLH(to_glm(eye), to_glm(target), glm::normalize(to_glm(up_unit))));
#else
        // Manual lookAt LH: +Z forward
        RMat4 M{};
        RVec3 f = Normalize(RVec3{ target.x - eye.x, target.y - eye.y, target.z - eye.z }); // forward (+Z)
        RVec3 s = Normalize(Cross(up_unit, f));  // right = up × f
        RVec3 u = Cross(f, s);                   // recomputed up

        // Column-major
        M.m[0] = s.x; M.m[1] = s.y; M.m[2] = s.z; M.m[3] = 0.f;
        M.m[4] = u.x; M.m[5] = u.y; M.m[6] = u.z; M.m[7] = 0.f;
        M.m[8] = f.x; M.m[9] = f.y; M.m[10] = f.z; M.m[11] = 0.f;
        M.m[12] = -(s.x * eye.x + s.y * eye.y + s.z * eye.z);
        M.m[13] = -(u.x * eye.x + u.y * eye.y + u.z * eye.z);
        M.m[14] = -(f.x * eye.x + f.y * eye.y + f.z * eye.z);
        M.m[15] = 1.f;
        return M;
#endif
    }

    RMat4 RMat4::PerspectiveFovLH_ZO(float fovY_rad, float aspect, float zNear, float zFar) {
#if defined(GLM_VERSION) // use GLM if present
        return from_glm(glm::perspectiveLH_ZO(fovY_rad, aspect, zNear, zFar));
#else
        // Manual D3D-style LH with ZERO-TO-ONE depth
        // f = cot(fov/2)
        float f = 1.0f / std::tan(0.5f * fovY_rad);
        float A = zFar / (zFar - zNear);
        float B = (-zNear * zFar) / (zFar - zNear);

        RMat4 M{};
        // Column-major fill
        M.m[0] = f / aspect; M.m[1] = 0.f; M.m[2] = 0.f;  M.m[3] = 0.f;
        M.m[4] = 0.f;        M.m[5] = f;   M.m[6] = 0.f;  M.m[7] = 0.f;
        M.m[8] = 0.f;        M.m[9] = 0.f; M.m[10] = A;    M.m[11] = 1.f;
        M.m[12] = 0.f;        M.m[13] = 0.f; M.m[14] = B;    M.m[15] = 0.f;
        return M;
#endif
    }

    RMat4 RMat4::OrthoLH_ZO(float left, float right, float bottom, float top, float zNear, float zFar) {
#if defined(GLM_VERSION)
        return from_glm(glm::orthoLH_ZO(left, right, bottom, top, zNear, zFar));
#else
        float rl = right - left;
        float tb = top - bottom;
        float fn = zFar - zNear;

        RMat4 M{};
        // Column-major
        M.m[0] = 2.f / rl;  M.m[1] = 0.f;        M.m[2] = 0.f;       M.m[3] = 0.f;
        M.m[4] = 0.f;       M.m[5] = 2.f / tb;   M.m[6] = 0.f;       M.m[7] = 0.f;
        M.m[8] = 0.f;       M.m[9] = 0.f;        M.m[10] = 1.f / fn;  M.m[11] = 0.f;
        M.m[12] = -(right + left) / rl;
        M.m[13] = -(top + bottom) / tb;
        M.m[14] = -zNear / fn;
        M.m[15] = 1.f;
        return M;
#endif
    }

    // ---------- RMat4 ops ----------
    RMat4 RMat4::operator*(const RMat4& rhs) const {
        glm::mat4 A = to_glm(*this);
        glm::mat4 B = to_glm(rhs);
        return from_glm(A * B);
    }

    RMat4& RMat4::operator*=(const RMat4& rhs) {
        *this = (*this) * rhs;
        return *this;
    }

    RMat4 RMat4::Transposed() const {
        return from_glm(glm::transpose(to_glm(*this)));
    }

    float RMat4::Determinant() const {
        return glm::determinant(to_glm(*this));
    }

    RMat4 RMat4::Inversed() const {
        return from_glm(glm::inverse(to_glm(*this)));
    }

    // ---------- transforms ----------
    RVec4 RMat4::Transform(const RVec4& v) const {
        glm::vec4 r = to_glm(*this) * to_glm(v); // column vectors, v' = M * v
        return from_glm(r);
    }

    RVec3 RMat4::TransformPoint(const RVec3& p) const {
        glm::vec4 hp = to_glm(*this) * glm::vec4(p.x, p.y, p.z, 1.0f);
        if (hp.w != 0.0f) {
            hp /= hp.w;
        }
        return from_glm(glm::vec3(hp));
    }

    RVec3 RMat4::TransformVector(const RVec3& v) const {
        glm::vec4 hv = to_glm(*this) * glm::vec4(v.x, v.y, v.z, 0.0f);
        return from_glm(glm::vec3(hv));
    }

    // ---------- free funcs ----------
    float Dot(const RVec3& a, const RVec3& b) { return glm::dot(to_glm(a), to_glm(b)); }
    RVec3 Cross(const RVec3& a, const RVec3& b) { return from_glm(glm::cross(to_glm(a), to_glm(b))); }
    float Length(const RVec3& v) { return glm::length(to_glm(v)); }
    RVec3 Normalize(const RVec3& v) { return from_glm(glm::normalize(to_glm(v))); }

} // namespace RMath
