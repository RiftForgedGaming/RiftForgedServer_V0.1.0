#include "include/RMath.hpp"

#define GLM_FORCE_ALIGNED
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace RMath {

    /* Internal Mapping Helpers */
    static inline const glm::mat4& as_glm(const RMat4& m) { return *reinterpret_cast<const glm::mat4*>(m.m); }
    static inline glm::mat4& as_glm(RMat4& m) { return *reinterpret_cast<glm::mat4*>(m.m); }
    static inline const glm::quat& as_glm(const RQuat& q) { return *reinterpret_cast<const glm::quat*>(&q.x); }
    static inline const glm::vec3& as_glm(const RVec3& v) { return *reinterpret_cast<const glm::vec3*>(&v.x); }

    /* Quaternion Implementations */
    RQuat RQuat::Identity() { return { 0.f, 0.f, 0.f, 1.f }; }

    RQuat RQuat::FromAxisAngle(const RVec3& axis, float angle_rad) {
        glm::quat q = glm::angleAxis(angle_rad, as_glm(axis));
        return { q.x, q.y, q.z, q.w };
    }

    RQuat RQuat::FromEulerXYZ(float rx, float ry, float rz) {
        glm::quat q = glm::quat(glm::vec3(rx, ry, rz)); // GLM default is XYZ
        return { q.x, q.y, q.z, q.w };
    }

    RQuat RQuat::LookAt(const RVec3& direction, const RVec3& up) {
        glm::quat q = glm::quatLookAt(glm::normalize(as_glm(direction)), as_glm(up));
        return { q.x, q.y, q.z, q.w };
    }

    RQuat RQuat::Normalized() const {
        glm::quat q = glm::normalize(as_glm(*this));
        return { q.x, q.y, q.z, q.w };
    }

    RQuat RQuat::operator*(const RQuat& rhs) const {
        // Contract: Apply 'this' then 'rhs' -> q_rhs * q_this
        glm::quat q = as_glm(rhs) * as_glm(*this);
        return { q.x, q.y, q.z, q.w };
    }

    /* Matrix Implementations */
    RMat4 RMat4::Identity() {
        RMat4 res;
        as_glm(res) = glm::mat4(1.0f);
        return res;
    }

    RMat4 RMat4::Translation(const RVec3& t) {
        RMat4 res;
        as_glm(res) = glm::translate(glm::mat4(1.0f), as_glm(t));
        return res;
    }

    RMat4 RMat4::Rotation(const RQuat& q) {
        RMat4 res;
        as_glm(res) = glm::mat4_cast(as_glm(q));
        return res;
    }

    RMat4 RMat4::Scale(const RVec3& s) {
        RMat4 res;
        as_glm(res) = glm::scale(glm::mat4(1.0f), as_glm(s));
        return res;
    }

    RMat4 RMat4::FromTRS(const RVec3& t, const RQuat& r, const RVec3& s) {
        RMat4 res;
        glm::mat4 m = glm::translate(glm::mat4(1.0f), as_glm(t));
        m *= glm::mat4_cast(as_glm(r));
        m = glm::scale(m, as_glm(s));
        as_glm(res) = m;
        return res;
    }

    RMat4 RMat4::PerspectiveFovRH_ZO(float fovY, float aspect, float zNear, float zFar) {
        RMat4 res;
        as_glm(res) = glm::perspective(fovY, aspect, zNear, zFar);
        return res;
    }

    RMat4 RMat4::LookAtRH(const RVec3& eye, const RVec3& target, const RVec3& up) {
        RMat4 res;
        as_glm(res) = glm::lookAt(as_glm(eye), as_glm(target), as_glm(up));
        return res;
    }

    RMat4 RMat4::operator*(const RMat4& rhs) const {
        RMat4 res;
        as_glm(res) = as_glm(*this) * as_glm(rhs);
        return res;
    }

    RMat4 RMat4::Inversed() const {
        RMat4 res;
        as_glm(res) = glm::inverse(as_glm(*this));
        return res;
    }

    RMat4 RMat4::Transposed() const {
        RMat4 res;
        as_glm(res) = glm::transpose(as_glm(*this));
        return res;
    }

    RVec3 RMat4::TransformPoint(const RVec3& p) const {
        glm::vec4 res = as_glm(*this) * glm::vec4(as_glm(p), 1.0f);
        if (std::abs(res.w) > 1e-6f) res /= res.w;
        return { res.x, res.y, res.z };
    }

    RVec3 RMat4::TransformVector(const RVec3& v) const {
        glm::vec4 res = as_glm(*this) * glm::vec4(as_glm(v), 0.0f);
        return { res.x, res.y, res.z };
    }

} // namespace RMath