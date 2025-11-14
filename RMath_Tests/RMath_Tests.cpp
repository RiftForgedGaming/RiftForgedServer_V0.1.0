// RMath_tests.cpp
#include <iostream>
#include <cmath>
#include <cstring>
#include <vector>
#include <cassert>

#include "include/RMath.hpp"
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_INLINE
// Test oracle (dev dependency only)
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

static constexpr float EPS = 1e-5f;

static bool approx(float a, float b, float eps = EPS) {
    return std::fabs(a - b) <= eps;
}

static bool approx_v(const float* a, const float* b, size_t n, float eps = EPS) {
    for (size_t i = 0; i < n; ++i) if (!approx(a[i], b[i], eps)) return false;
    return true;
}

static void expect(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << std::endl;
        std::abort();
    }
}

static void print_mat(const char* name, const float* m) {
    std::cout << name << " (row-major view):\n";
    for (int r = 0; r < 4; ++r) {
        std::cout << "  ";
        for (int c = 0; c < 4; ++c) {
            std::cout << m[c * 4 + r] << (c == 3 ? "" : " ");
        }
        std::cout << "\n";
    }
}

static void test_layout_column_major() {
    using namespace RMath;
    RMat4 M = RMat4::Identity();

    // By contract, column-major: m[col*4 + row]
    // Set a few entries and verify they land where expected.
    M.at(0, 0) = 11.0f; // row 0, col 0
    M.at(1, 2) = 22.0f; // row 1, col 2
    M.at(3, 1) = 33.0f; // row 3, col 1

    expect(approx(M.data()[0 * 4 + 0], 11.0f), "layout: (0,0) not at m[0]");
    expect(approx(M.data()[2 * 4 + 1], 22.0f), "layout: (1,2) not at m[9]");
    expect(approx(M.data()[1 * 4 + 3], 33.0f), "layout: (3,1) not at m[7]");
}

static void test_identity_and_mul() {
    using namespace RMath;
    RMat4 I = RMat4::Identity();
    RMat4 A = RMat4::Identity();
    A.at(0, 0) = 2.0f; A.at(1, 1) = 3.0f; A.at(2, 2) = 4.0f; A.at(3, 3) = 1.0f;

    RMat4 L = I * A;
    RMat4 R = A * I;

    expect(approx_v(L.data(), A.data(), 16), "I * A != A");
    expect(approx_v(R.data(), A.data(), 16), "A * I != A");
}

static void test_lookat_perspective_pipeline() {
    using namespace RMath;

    // Camera/view (RH): eye at (0,0,5) looking at origin; up=(0,1,0)
    RVec3 eye{ 0,0,5 };
    RVec3 tgt{ 0,0,0 };
    RVec3 up{ 0,1,0 };
    RMat4 V = RMat4::LookAtRH(eye, tgt, up);

    // Projection RH, depth 0..1
    float fovY = 60.0f * 3.1415926535f / 180.0f;
    float aspect = 1.0f;
    float zn = 0.1f, zf = 100.0f;
    RMat4 P = RMat4::PerspectiveFovRH_ZO(fovY, aspect, zn, zf);

    RMat4 VP = P * V;

    // Compare with GLM oracle (same conventions: RH, zero-to-one depth)
    glm::mat4 gV = glm::lookAtRH(glm::vec3(eye.x, eye.y, eye.z),
        glm::vec3(tgt.x, tgt.y, tgt.z),
        glm::vec3(up.x, up.y, up.z));
    glm::mat4 gP = glm::perspectiveRH_ZO(fovY, aspect, zn, zf);
    glm::mat4 gVP = gP * gV;

    expect(approx_v(VP.data(), glm::value_ptr(gVP), 16), "VP mismatch vs GLM (RH_ZO)");

    // Transform a point and compare
    RVec3 p{ 0,0,0 }; // origin
    RVec4 hp = VP.Transform(RVec4{ p.x, p.y, p.z, 1.0f });

    glm::vec4 ghp = gVP * glm::vec4(0, 0, 0, 1);
    expect(approx(hp.x, ghp.x) && approx(hp.y, ghp.y) &&
        approx(hp.z, ghp.z) && approx(hp.w, ghp.w),
        "VP * p mismatch vs GLM");
}

static void test_trs_and_transform_helpers() {
    using namespace RMath;

    // TRS: translate (1,2,3), rotate 90° around Z, scale (2,2,2)
    RVec3 T{ 1,2,3 };
    RVec3 S{ 2,2,2 };
    float angle = 90.0f * 3.1415926535f / 180.0f;
    RQuat Q = RQuat::FromAxisAngle(RVec3{ 0,0,1 }, angle);

    RMat4 M = RMat4::FromTRS(T, Q, S);

    // Point (1,0,0) should rotate to (0,1,0) then scale to (0,2,0) then translate -> (1,4,3)
    RVec3 p{ 1,0,0 };
    RVec3 out = M.TransformPoint(p);
    expect(approx(out.x, 1.0f) && approx(out.y, 4.0f) && approx(out.z, 3.0f),
        "FromTRS/TransformPoint failed for 90deg Z rot, uniform scale, translate");

    // A pure vector should not be affected by translation
    RVec3 v{ 1,0,0 };
    RVec3 vtx = M.TransformVector(v);
    // After rot+scale only: (1,0,0) -> (0,1,0) -> (0,2,0)
    expect(approx(vtx.x, 0.0f) && approx(vtx.y, 2.0f) && approx(vtx.z, 0.0f),
        "TransformVector should ignore translation");
}

static void test_inverse() {
    using namespace RMath;

    RMat4 A = RMat4::FromTRS(RVec3{ 3,-2,5 },
        RQuat::FromEulerXYZ(0.2f, -0.4f, 0.7f),
        RVec3{ 1.5f, 0.5f, 2.0f });

    RMat4 Ai = A.Inversed();
    RMat4 I = A * Ai;

    // Compare to identity
    RMat4 Id = RMat4::Identity();
    expect(approx_v(I.data(), Id.data(), 16, 1e-4f), "A * inverse(A) != I (within tolerance)");
}

int main() {
    std::cout << "RMath wrapper tests starting...\n";

    test_layout_column_major();
    std::cout << " - layout ok\n";

    test_identity_and_mul();
    std::cout << " - identity/mul ok\n";

    test_lookat_perspective_pipeline();
    std::cout << " - view/projection pipeline ok\n";

    test_trs_and_transform_helpers();
    std::cout << " - TRS + transform helpers ok\n";

    test_inverse();
    std::cout << " - inverse ok\n";

    std::cout << "[PASS] All tests succeeded.\n";
    return 0;
}
