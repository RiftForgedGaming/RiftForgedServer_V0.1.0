// RiftAnimation_Bench2.cpp — SDL2 + OpenGL + GLAD + GLSL (GPU skinning, ozz + GLB) with Safe Draw + Debug
// Build: /std:c++20 /O2 (Runtime /MD recommended to match vcpkg) 
// Link : ozz_animation.lib; ozz_base.lib; SDL2; glad; opengl32.lib; (tinygltf is header-only here)
// Notes: Column-major everywhere; multiply as M * v. Integer joint indices, 4 weights per vertex.
// Put near your includes if these enums aren't defined by your headers:
#ifndef GL_DEBUG_OUTPUT
#define GL_DEBUG_OUTPUT              0x92E0
#define GL_DEBUG_OUTPUT_SYNCHRONOUS  0x8242
#endif

#define _CRT_SECURE_NO_WARNINGS
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <glad/glad.h>

#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/base/io/stream.h>

#include "include/RiftAnimations/RiftAnimations.hpp" // RF::RigPackage, RF::Player

// tinygltf (header-only) for GLB mesh + skin read
#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define TINYGLTF_NO_EXTERNAL_IMAGE
#include "../thirdparty/tinygltf/tiny_gltf.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <filesystem>
#include <iostream>
#include <algorithm>
#include <unordered_map>
#include <limits>

//========================= Minimal Math (column-major) =========================
struct Mat4 { float m[16]; };
struct Vec3 { float x, y, z; };
struct AABB { Vec3 min, max; };

static inline Mat4 Identity() { Mat4 M{}; M.m[0] = M.m[5] = M.m[10] = M.m[15] = 1.0f; return M; }
static inline Mat4 Mul(const Mat4& A, const Mat4& B) {
    Mat4 R{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            R.m[c * 4 + r] = A.m[0 * 4 + r] * B.m[c * 4 + 0] + A.m[1 * 4 + r] * B.m[c * 4 + 1] +
            A.m[2 * 4 + r] * B.m[c * 4 + 2] + A.m[3 * 4 + r] * B.m[c * 4 + 3];
    return R;
}
static inline Vec3 TransformPoint(const Mat4& M, const Vec3& v) {
    float X = M.m[0] * v.x + M.m[4] * v.y + M.m[8] * v.z + M.m[12];
    float Y = M.m[1] * v.x + M.m[5] * v.y + M.m[9] * v.z + M.m[13];
    float Z = M.m[2] * v.x + M.m[6] * v.y + M.m[10] * v.z + M.m[14];
    float W = M.m[3] * v.x + M.m[7] * v.y + M.m[11] * v.z + M.m[15];
    if (W != 0.f) { X /= W; Y /= W; Z /= W; }
    return { X,Y,Z };
}
static inline Mat4 Perspective(float fov_deg, float aspect, float zn, float zf) {
    const float f = 1.0f / std::tan(fov_deg * 3.1415926535f / 180.0f * 0.5f);
    Mat4 M{}; M.m[0] = f / aspect; M.m[5] = f; M.m[10] = (zf + zn) / (zn - zf); M.m[11] = (2.0f * zf * zn) / (zn - zf); M.m[14] = -1.0f; return M;
}
static inline Mat4 LookAt(const Vec3& eye, const Vec3& at, const Vec3& up) {
    Vec3 f{ at.x - eye.x, at.y - eye.y, at.z - eye.z };
    float fl = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z); if (fl == 0) fl = 1; f.x /= fl; f.y /= fl; f.z /= fl;
    Vec3 s{ f.y * up.z - f.z * up.y, f.z * up.x - f.x * up.z, f.x * up.y - f.y * up.x };
    float sl = std::sqrt(s.x * s.x + s.y * s.y + s.z * s.z); if (sl == 0) sl = 1; s.x /= sl; s.y /= sl; s.z /= sl;
    Vec3 u{ s.y * f.z - s.z * f.y, s.z * f.x - s.x * f.z, s.x * f.y - s.y * f.x };
    Mat4 M{};
    M.m[0] = s.x;  M.m[1] = s.y;  M.m[2] = s.z;  M.m[3] = 0.0f;
    M.m[4] = u.x;  M.m[5] = u.y;  M.m[6] = u.z;  M.m[7] = 0.0f;
    M.m[8] = -f.x; M.m[9] = -f.y; M.m[10] = -f.z; M.m[11] = 0.0f;
    M.m[12] = -(s.x * eye.x + s.y * eye.y + s.z * eye.z);
    M.m[13] = -(u.x * eye.x + u.y * eye.y + u.z * eye.z);
    M.m[14] = (f.x * eye.x + f.y * eye.y + f.z * eye.z);
    M.m[15] = 1.0f; return M;
}
static inline Mat4 FromOzz(const ozz::math::Float4x4& oz) { Mat4 M; std::memcpy(M.m, &oz, sizeof(float) * 16); return M; }

static inline Mat4 Inverse(const Mat4& A) { // general 4x4 inverse
    double a[16], inv[16];
    for (int i = 0; i < 16; ++i) a[i] = A.m[i];
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] - a[4] * a[1] * a[11] + a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    Mat4 R{}; if (std::fabs(det) < 1e-12) { R = Identity(); }
    else { det = 1.0 / det; for (int i = 0; i < 16; ++i) R.m[i] = float(inv[i] * det); }
    return R;
}

//========================= Mesh & Skin containers =========================
struct BindVertex { float px, py, pz; uint16_t j0, j1, j2, j3; float w0, w1, w2, w3; };
struct CpuPart {
    std::vector<BindVertex> verts;
    std::vector<uint32_t>   idx;
    ozz::math::Float4x4     nodeWorld = ozz::math::Float4x4::identity();
    int                     skinSlot = -1;
};
struct CpuModel {
    std::vector<CpuPart>                             parts;
    std::vector<std::vector<ozz::math::Float4x4>>    invBindGLB_slots; // per skin, OZZ-ordered
    std::vector<ozz::math::Float4x4>                 invBindOZZ;       // OZZ bind inverse
    int                                              jointCount = 0;
    bool                                             loaded = false;
};

//========================= GL helpers & debug =========================
static const char* GlErrToStr(GLenum e) {
    switch (e) {
    case GL_NO_ERROR: return "GL_NO_ERROR";
    case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
    case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
    case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
    case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
    case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
    default: return "GL_UNKNOWN_ERROR";
    }
}
static bool CheckGLErr(const char* where) {
    bool any = false;
    for (GLenum e = glGetError(); e != GL_NO_ERROR; e = glGetError()) {
        std::fprintf(stderr, "[GL ERROR] at %s : %s (0x%04x)\n", where, GlErrToStr(e), (unsigned)e);
        any = true;
    }
    return !any;
}
static void APIENTRY GlDebugCallback(GLenum source, GLenum type, GLuint id, GLenum severity,
    GLsizei length, const GLchar* message, const void* userParam) {
    (void)length; (void)userParam;
    std::fprintf(stderr, "[GLDBG] src=0x%x type=0x%x sev=0x%x id=%u : %s\n", source, type, severity, id, message);
}
static void TryEnableGLDebug() {
    // If GLAD didn’t load the symbol, the pointer will be null — no macros required.
    if (glDebugMessageCallback) {
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(GlDebugCallback, nullptr);
        std::puts("[gl] Debug output enabled (glDebugMessageCallback available).");
    }
    else {
        std::puts("[gl] Debug output not available (no glDebugMessageCallback).");
    }
}
static GLuint CompileShader(GLenum type, const char* src, const char* label) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    GLint len = 0; glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
    if (!ok || len > 1) {
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 1) glGetShaderInfoLog(s, len, nullptr, log.data());
        std::fprintf(stderr, "[shader] %s compile %s\n%s\n",
            label, ok ? "SUCCESS" : "!SUCCESS", log.c_str());
    }
    else {
        std::fprintf(stdout, "[shader] %s compile SUCCESS\n", label);
    }
    return s;
}
static GLuint LinkProgram(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs); glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    GLint len = 0; glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
    if (!ok || len > 1) {
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 1) glGetProgramInfoLog(p, len, nullptr, log.data());
        std::fprintf(stderr, "[program] link %s\n%s\n", ok ? "SUCCESS" : "!SUCCESS", log.c_str());
    }
    else {
        std::fprintf(stdout, "[program] link SUCCESS\n");
    }
    glDetachShader(p, vs); glDetachShader(p, fs);
    glDeleteShader(vs); glDeleteShader(fs);
    return p;
}

//========================= GLSL (embedded) =========================
static const char* kVS = R"GLSL(
#version 330 core
#define MAX_BONES 128
layout(location=0) in vec3 aPos;
layout(location=1) in uvec4 aJoints;  // integer attribute (ushort on CPU side)
layout(location=2) in vec4  aWeights;

uniform mat4 uBones[MAX_BONES]; // model * invBind per joint
uniform mat4 uModel;            // node/world transform (if any)
uniform mat4 uViewProj;

void main(){
    vec4 P = vec4(aPos, 1.0);
    // Safe Draw path feeds identity bones, so this still works.
    vec4 skinned =
          (uBones[aJoints.x] * P) * aWeights.x
        + (uBones[aJoints.y] * P) * aWeights.y
        + (uBones[aJoints.z] * P) * aWeights.z
        + (uBones[aJoints.w] * P) * aWeights.w;
    gl_Position = uViewProj * uModel * skinned;
}
)GLSL";

static const char* kFS = R"GLSL(
#version 330 core
out vec4 FragColor;
uniform vec3 uColor;
void main(){ FragColor = vec4(uColor, 1.0); }
)GLSL";

//========================= GL per-part buffers =========================
struct GLPart {
    GLuint vao = 0, vbo = 0, ebo = 0;
    GLsizei indexCount = 0;
    int skinSlot = -1;
    ozz::math::Float4x4 nodeWorld = ozz::math::Float4x4::identity();
};
struct GLMesh { std::vector<GLPart> parts; };

static void BuildGLFromCpu(const CpuModel& src, GLMesh& out) {
    struct GLVert { float px, py, pz; uint16_t j[4]; float w[4]; }; // tightly packed
    out.parts.resize(src.parts.size());
    for (size_t i = 0; i < src.parts.size(); ++i) {
        const CpuPart& cp = src.parts[i];
        GLPart gp; gp.skinSlot = cp.skinSlot; gp.nodeWorld = cp.nodeWorld;
        gp.indexCount = (GLsizei)cp.idx.size();

        std::vector<GLVert> verts(cp.verts.size());
        for (size_t v = 0; v < cp.verts.size(); ++v) {
            const auto& s = cp.verts[v];
            auto& d = verts[v];
            d.px = s.px; d.py = s.py; d.pz = s.pz;
            d.j[0] = s.j0; d.j[1] = s.j1; d.j[2] = s.j2; d.j[3] = s.j3;
            d.w[0] = s.w0; d.w[1] = s.w1; d.w[2] = s.w2; d.w[3] = s.w3;
        }

        glGenVertexArrays(1, &gp.vao);
        glGenBuffers(1, &gp.vbo);
        glGenBuffers(1, &gp.ebo);

        glBindVertexArray(gp.vao);
        glBindBuffer(GL_ARRAY_BUFFER, gp.vbo);
        glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(GLVert), verts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gp.ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, cp.idx.size() * sizeof(uint32_t), cp.idx.data(), GL_STATIC_DRAW);

        const GLsizei stride = (GLsizei)sizeof(GLVert);
        uintptr_t offPos = 0;
        uintptr_t offJ = offsetof(GLVert, j);
        uintptr_t offW = offsetof(GLVert, w);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void*)offPos);

        glEnableVertexAttribArray(1);
        glVertexAttribIPointer(1, 4, GL_UNSIGNED_SHORT, stride, (const void*)offJ); // integer attribute!

        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (const void*)offW);

        glBindVertexArray(0);

        out.parts[i] = gp;

        std::printf("[gl] part %zu: Verts=%zu (%zu bytes), Indices=%zu (%zu bytes)\n",
            i, verts.size(), verts.size() * sizeof(GLVert), cp.idx.size(), cp.idx.size() * sizeof(uint32_t));
    }
    CheckGLErr("BuildGLFromCpu");
}

//========================= GLB loader (trimmed; OZZ-ordered invBind) =========================
static std::string Canon(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    static const char* pre[] = { "mixamorig:","mixamo:","armature/","armature|","armature_","rig:","rig/","skeleton/","skeleton|","skeleton_","root/","root|","root_","def-","def_" };
    for (const char* p : pre) { size_t L = std::strlen(p); if (s.rfind(p, 0) == 0) { s.erase(0, L); break; } }
    std::string t; t.reserve(s.size());
    for (char c : s) { if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) t.push_back(c); }
    return t;
}

static void NodeLocalMatrix(const tinygltf::Node& nd, float M[16]) {
    float T[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float R[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float S[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    if (!nd.matrix.empty() && nd.matrix.size() == 16) { for (int i = 0; i < 16; ++i) M[i] = (float)nd.matrix[i]; return; }
    if (nd.translation.size() == 3) { T[12] = (float)nd.translation[0]; T[13] = (float)nd.translation[1]; T[14] = (float)nd.translation[2]; }
    if (nd.rotation.size() == 4) {
        float x = (float)nd.rotation[0], y = (float)nd.rotation[1], z = (float)nd.rotation[2], w = (float)nd.rotation[3];
        float xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z, wx = w * x, wy = w * y, wz = w * z;
        R[0] = 1 - 2 * (yy + zz); R[4] = 2 * (xy - wz);   R[8] = 2 * (xz + wy);
        R[1] = 2 * (xy + wz);   R[5] = 1 - 2 * (xx + zz); R[9] = 2 * (yz - wx);
        R[2] = 2 * (xz - wy);   R[6] = 2 * (yz + wx);   R[10] = 1 - 2 * (xx + yy);
    }
    if (nd.scale.size() == 3) { S[0] = (float)nd.scale[0]; S[5] = (float)nd.scale[1]; S[10] = (float)nd.scale[2]; }
    auto mul = [&](const float* A, const float* B, float* R) {
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) R[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3];
        };
    float TR[16], TRS[16]; mul(T, R, TR); mul(TR, S, TRS); std::memcpy(M, TRS, sizeof(TRS));
}
static void BuildWorldMatrices(const tinygltf::Model& model, std::vector<ozz::math::Float4x4>& worldOut) {
    size_t N = model.nodes.size(); worldOut.resize(N);
    std::vector<int> parent(N, -1); for (size_t i = 0; i < N; ++i) for (int ch : model.nodes[i].children) if ((size_t)ch < N) parent[ch] = (int)i;
    std::vector<float> local(16 * N), world(16 * N);
    for (size_t i = 0; i < N; ++i) NodeLocalMatrix(model.nodes[i], &local[16 * i]);
    auto mul = [&](const float* A, const float* B, float* R) {
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) R[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3];
        };
    for (size_t i = 0; i < N; ++i) {
        float* dst = &world[16 * i];
        if (parent[i] < 0) std::memcpy(dst, &local[16 * i], sizeof(float) * 16);
        else { float tmp[16]; mul(&world[16 * (size_t)parent[i]], &local[16 * i], tmp); std::memcpy(dst, tmp, sizeof(tmp)); }
        std::memcpy(&worldOut[i], dst, sizeof(float) * 16);
    }
}

static bool ReadAccessorFloats(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<float>& out) {
    if (acc.bufferView < 0 || acc.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT) return false;
    const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    int comps = acc.type == TINYGLTF_TYPE_SCALAR ? 1 : acc.type == TINYGLTF_TYPE_VEC2 ? 2 : acc.type == TINYGLTF_TYPE_VEC3 ? 3 : acc.type == TINYGLTF_TYPE_VEC4 ? 4 : acc.type == TINYGLTF_TYPE_MAT4 ? 16 : 0;
    if (!comps) return false;
    size_t stride = acc.ByteStride(bv) ? acc.ByteStride(bv) : (size_t)comps * sizeof(float);
    size_t base = (size_t)bv.byteOffset + (size_t)acc.byteOffset, need = base + stride * (size_t)acc.count;
    if (need > buf.data.size()) return false;
    out.resize((size_t)acc.count * comps);
    for (size_t i = 0; i < (size_t)acc.count; ++i) std::memcpy(&out[i * comps], buf.data.data() + base + i * stride, comps * sizeof(float));
    return true;
}
template<typename T>
static bool ReadAccessorVec(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<T>& out, int comps, int ct) {
    if (acc.bufferView < 0 || acc.componentType != ct) return false;
    const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    size_t el = tinygltf::GetComponentSizeInBytes(acc.componentType);
    size_t stride = acc.ByteStride(bv) ? acc.ByteStride(bv) : (size_t)comps * el;
    size_t base = (size_t)bv.byteOffset + (size_t)acc.byteOffset, need = base + stride * (size_t)acc.count;
    if (need > buf.data.size()) return false;
    out.resize((size_t)acc.count * (size_t)comps);
    for (size_t i = 0; i < (size_t)acc.count; ++i) std::memcpy(&out[i * comps], buf.data.data() + base + i * stride, (size_t)comps * el);
    return true;
}
static bool ReadIndices(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<uint32_t>& out) {
    if (acc.bufferView < 0) return false;
    const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    const uint8_t* src = buf.data.data() + (size_t)bv.byteOffset + (size_t)acc.byteOffset;
    out.resize((size_t)acc.count);
    switch (acc.componentType) {
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: for (size_t i = 0; i < (size_t)acc.count; ++i) out[i] = ((const uint8_t*)src)[i]; return true;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: { const uint16_t* p = (const uint16_t*)src; for (size_t i = 0; i < (size_t)acc.count; ++i) out[i] = p[i]; return true; }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: std::memcpy(out.data(), src, (size_t)acc.count * sizeof(uint32_t)); return true;
    default: return false;
    }
}

// Minimal GLB→OZZ joint mapping by canonical name; hips fallback.
static bool LoadGLBToCpuModel(const std::filesystem::path& glbPath,
    const ozz::animation::Skeleton& ozzSkel,
    CpuModel& out)
{
    tinygltf::TinyGLTF loader; tinygltf::Model model; std::string err, wrn;
    if (!loader.LoadBinaryFromFile(&model, &err, &wrn, glbPath.string())) { std::cerr << "tinygltf failed: " << err << "\n"; return false; }
    if (model.nodes.empty()) { std::cerr << "GLB has no nodes\n"; return false; }

    std::vector<ozz::math::Float4x4> nodeWorld; BuildWorldMatrices(model, nodeWorld);

    // OZZ name canon map
    const int ozzJ = ozzSkel.num_joints(); out.jointCount = ozzJ;
    std::unordered_map<std::string, int> ozzByName;
    {
        auto names = ozzSkel.joint_names();
        for (int i = 0; i < ozzJ; ++i) ozzByName.emplace(Canon(names[i]), i);
    }
    int hipsIndex = 0; if (auto it = ozzByName.find("hips"); it != ozzByName.end()) hipsIndex = it->second;
    else if (auto it = ozzByName.find("pelvis"); it != ozzByName.end()) hipsIndex = it->second;

    // Track used skins
    std::vector<int> usedSkinsVec; std::unordered_map<int, bool> used;
    for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
        const auto& nd = model.nodes[ni];
        if (nd.mesh < 0 || nd.skin < 0) continue;
        const auto& me = model.meshes[nd.mesh];
        for (const auto& p : me.primitives) {
            if (p.attributes.count("JOINTS_0") && p.attributes.count("WEIGHTS_0")) {
                if (!used[nd.skin]) { used[nd.skin] = true; usedSkinsVec.push_back(nd.skin); }
                break;
            }
        }
    }
    if (usedSkinsVec.empty()) { std::cerr << "[mesh] no skinned primitives.\n"; out.loaded = false; return true; }

    // OZZ inv-binds (inverse of bind-world)
    out.invBindOZZ.assign(ozzJ, ozz::math::Float4x4::identity());
    {
        std::vector<ozz::math::Float4x4> bindW(ozzJ);
        ozz::animation::LocalToModelJob l2m; l2m.skeleton = &ozzSkel; l2m.input = ozzSkel.joint_rest_poses();
        l2m.output = ozz::span<ozz::math::Float4x4>(bindW.data(), bindW.size()); (void)l2m.Run();
        for (int j = 0; j < ozzJ; ++j) { Mat4 B = FromOzz(bindW[j]); Mat4 Inv = Inverse(B); std::memcpy(&out.invBindOZZ[j], Inv.m, sizeof(float) * 16); }
    }

    // Build per-skin OZZ-ordered invBind arrays + parts
    for (int skinIndex : usedSkinsVec) {
        const auto& skin = model.skins[skinIndex];
        if (skin.inverseBindMatrices < 0) { std::cerr << "[skin " << skinIndex << "] missing inverseBindMatrices\n"; continue; }
        const auto& accIBM = model.accessors[skin.inverseBindMatrices];
        if (accIBM.type != TINYGLTF_TYPE_MAT4 || accIBM.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT) { std::cerr << "[skin " << skinIndex << "] IBM not mat4\n"; continue; }

        std::vector<float> ibm; if (!ReadAccessorFloats(model, accIBM, ibm)) { std::cerr << "[skin " << skinIndex << "] IBM read failed\n"; continue; }
        const int glbJointCount = (int)accIBM.count;

        std::vector<int> glbToOzz(glbJointCount, -1);
        for (int gj = 0; gj < glbJointCount; ++gj) {
            int nodeJ = skin.joints[gj];
            std::string nm = (nodeJ >= 0 && (size_t)nodeJ < model.nodes.size()) ? model.nodes[nodeJ].name : std::string();
            auto it = ozzByName.find(Canon(nm));
            if (it != ozzByName.end()) glbToOzz[gj] = it->second;
        }

        std::vector<ozz::math::Float4x4> invBindGLB(ozzJ, ozz::math::Float4x4::identity());
        for (int gj = 0; gj < glbJointCount; ++gj) {
            int oi = glbToOzz[gj];
            if (oi >= 0) { ozz::math::Float4x4 M{}; std::memcpy(&M, &ibm[(size_t)gj * 16], sizeof(float) * 16); invBindGLB[oi] = M; }
        }
        int slot = (int)out.invBindGLB_slots.size();
        out.invBindGLB_slots.push_back(std::move(invBindGLB));

        // Add nodes that reference this skin
        for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
            const auto& nd = model.nodes[ni];
            if (nd.skin != skinIndex || nd.mesh < 0) continue;
            const auto& me = model.meshes[nd.mesh];

            CpuPart part; part.skinSlot = slot; part.nodeWorld = nodeWorld[ni];

            for (const auto& prim : me.primitives) {
                auto itPos = prim.attributes.find("POSITION");
                auto itJ = prim.attributes.find("JOINTS_0");
                auto itW = prim.attributes.find("WEIGHTS_0");
                if (itPos == prim.attributes.end() || itJ == prim.attributes.end() || itW == prim.attributes.end()) continue;

                const auto& accPos = model.accessors[itPos->second];
                const auto& accJ = model.accessors[itJ->second];
                const auto& accW = model.accessors[itW->second];

                std::vector<float> pos; if (!ReadAccessorFloats(model, accPos, pos) || accPos.type != TINYGLTF_TYPE_VEC3) continue;

                std::vector<uint16_t> j16;
                if (accJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                    if (!ReadAccessorVec<uint16_t>(model, accJ, j16, 4, TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)) continue;
                }
                else if (accJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
                    std::vector<uint8_t> j8; if (!ReadAccessorVec<uint8_t>(model, accJ, j8, 4, TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)) continue;
                    j16.resize(j8.size()); for (size_t i = 0; i < j8.size(); ++i) j16[i] = j8[i];
                }
                else continue;

                std::vector<float> wts; if (!ReadAccessorFloats(model, accW, wts) || accW.type != TINYGLTF_TYPE_VEC4) continue;

                if (prim.indices < 0) continue;
                const auto& accIdx = model.accessors[prim.indices];
                std::vector<uint32_t> idx; if (!ReadIndices(model, accIdx, idx)) continue;

                size_t base = part.verts.size();
                part.verts.resize(base + accPos.count);

                for (size_t i = 0; i < accPos.count; ++i) {
                    BindVertex v{};
                    v.px = pos[i * 3 + 0]; v.py = pos[i * 3 + 1]; v.pz = pos[i * 3 + 2];
                    uint16_t gj[4] = { j16[i * 4 + 0], j16[i * 4 + 1], j16[i * 4 + 2], j16[i * 4 + 3] };
                    float    wt[4] = { wts[i * 4 + 0], wts[i * 4 + 1], wts[i * 4 + 2], wts[i * 4 + 3] };

                    int oj[4] = { -1,-1,-1,-1 }; bool any = false;
                    for (int k = 0; k < 4; ++k) { int m = (gj[k] < (uint16_t)glbJointCount) ? glbToOzz[gj[k]] : -1; oj[k] = m; if (m < 0 || wt[k] <= 0) wt[k] = 0; else any = true; }
                    if (!any) { oj[0] = hipsIndex; wt[0] = 1.f; oj[1] = oj[2] = oj[3] = hipsIndex; wt[1] = wt[2] = wt[3] = 0.f; }
                    float s = wt[0] + wt[1] + wt[2] + wt[3]; if (s <= 0) s = 1; wt[0] /= s; wt[1] /= s; wt[2] /= s; wt[3] /= s;

                    v.j0 = (uint16_t)std::max(0, oj[0]); v.w0 = wt[0];
                    v.j1 = (uint16_t)std::max(0, oj[1]); v.w1 = wt[1];
                    v.j2 = (uint16_t)std::max(0, oj[2]); v.w2 = wt[2];
                    v.j3 = (uint16_t)std::max(0, oj[3]); v.w3 = wt[3];
                    part.verts[base + i] = v;
                }
                size_t old = part.idx.size(); part.idx.resize(old + idx.size());
                for (size_t i = 0; i < idx.size(); ++i) part.idx[old + i] = (uint32_t)base + idx[i];
            }
            if (!part.verts.empty() && !part.idx.empty()) out.parts.push_back(std::move(part));
        }
    }
    out.loaded = !out.parts.empty();
    std::cout << "[ok] GLB aggregated: skins=" << out.invBindGLB_slots.size() << " parts=" << out.parts.size() << " joints=" << out.jointCount << "\n";
    return true;
}

//========================= Diagnostics helpers =========================
static uint64_t fnv1a64(const void* d, size_t n) { const uint8_t* p = (const uint8_t*)d; uint64_t h = 1469598103934665603ull; while (n--) { h ^= *p++; h *= 1099511628211ull; } return h; }

static void PrintGLCaps() {
    GLint comps = 0, vtxAttrs = 0, uniVecs = 0, uniBlocks = 0, maxUBOSize = 0, maxVtxUniComp = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &vtxAttrs);
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &maxVtxUniComp);
    glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxUBOSize);
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &comps);
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &uniVecs); // may be 0 on desktop
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_BLOCKS, &uniBlocks);
    std::printf("GL caps: ATTRS=%d  VERT_UNI_COMP=%d (~mat4 %d)  UNI_VECS=%d  UNI_BLOCKS=%d  MAX_UBO_SIZE=%d\n",
        vtxAttrs, maxVtxUniComp, maxVtxUniComp / 16, uniVecs, uniBlocks, maxUBOSize);
}
static void PrintHelp() {
    std::puts("---- Controls ----");
    std::puts("WASD/QE: move camera   Arrows: nudge look-at   R: reset camera");
    std::puts("SPACE: pause  , / . : prev/next clip   -/+: speed");
    std::puts("B: Safe Draw (bypass skinning)   N: Use Node Transform");
    std::puts("O: Toggle InvBind source (OZZ vs GLB)   Y: Snap camera to AABB");
    std::puts("1/2/3: Fill/Wire/Points   D: Depth Test   C: Cull   P: Print AABB each frame (throttled)");
    std::puts("H: print this help");
}

static void ValidateVertices(const CpuPart& part, int jointCount, int sampleCount = 16) {
    int badIdx = 0; int badW = 0;
    size_t N = part.verts.size();
    for (size_t i = 0; i < N; ++i) {
        const auto& v = part.verts[i];
        uint16_t J[4] = { v.j0,v.j1,v.j2,v.j3 };
        float W[4] = { v.w0,v.w1,v.w2,v.w3 };
        for (int k = 0; k < 4; ++k) if (J[k] >= (uint16_t)jointCount) { ++badIdx; if (badIdx <= sampleCount) std::printf("[warn] vert %zu joint[%d]=%u >= %d\n", i, k, J[k], jointCount); }
        float s = W[0] + W[1] + W[2] + W[3];
        if (!(s > 0.0f && std::isfinite(s))) { ++badW; if (badW <= sampleCount) std::printf("[warn] vert %zu bad weight sum=%.6f\n", i, s); }
    }
    if (badIdx == 0 && badW == 0) std::puts("[ok] vertex indices/weights validated.");
    else std::printf("[info] validation finished: badIdx=%d badWeights=%d\n", badIdx, badW);
}

static AABB ComputeBindAABB(const CpuPart& part) {
    AABB b; b.min = { +std::numeric_limits<float>::infinity(),+std::numeric_limits<float>::infinity(),+std::numeric_limits<float>::infinity() };
    b.max = { -std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity() };
    for (const auto& v : part.verts) {
        if (!std::isfinite(v.px) || !std::isfinite(v.py) || !std::isfinite(v.pz)) continue;
        b.min.x = std::min(b.min.x, v.px); b.min.y = std::min(b.min.y, v.py); b.min.z = std::min(b.min.z, v.pz);
        b.max.x = std::max(b.max.x, v.px); b.max.y = std::max(b.max.y, v.py); b.max.z = std::max(b.max.z, v.pz);
    }
    return b;
}
static AABB TransformAABB(const AABB& a, const Mat4& M) {
    // conservative: transform 8 corners and bound
    Vec3 c[8] = {
        {a.min.x,a.min.y,a.min.z},{a.max.x,a.min.y,a.min.z},{a.min.x,a.max.y,a.min.z},{a.max.x,a.max.y,a.min.z},
        {a.min.x,a.min.y,a.max.z},{a.max.x,a.min.y,a.max.z},{a.min.x,a.max.y,a.max.z},{a.max.x,a.max.y,a.max.z}
    };
    AABB b; b.min = { +INFINITY,+INFINITY,+INFINITY }; b.max = { -INFINITY,-INFINITY,-INFINITY };
    for (int i = 0; i < 8; ++i) {
        Vec3 w = TransformPoint(M, c[i]); b.min.x = std::min(b.min.x, w.x); b.min.y = std::min(b.min.y, w.y); b.min.z = std::min(b.min.z, w.z);
        b.max.x = std::max(b.max.x, w.x); b.max.y = std::max(b.max.y, w.y); b.max.z = std::max(b.max.z, w.z);
    }
    return b;
}
static void PrintAABB(const char* tag, const AABB& b) {
    std::printf("%s AABB: min(%.3f,%.3f,%.3f)  max(%.3f,%.3f,%.3f)  size(%.3f,%.3f,%.3f)\n",
        tag, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z, b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z);
}

//========================= Main =========================
int main(int argc, char** argv) {
    // --- SDL + GL context ---
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) { std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    int W = 1280, H = 720;
    SDL_Window* win = SDL_CreateWindow("RiftAnimation Bench2 (OpenGL+SafeDraw+Debug)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!win) { std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError()); return 2; }

    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) { std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError()); return 3; }
    SDL_GL_MakeCurrent(win, ctx);
    SDL_GL_SetSwapInterval(1); // vsync

    if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) { std::fprintf(stderr, "GLAD init failed\n"); return 4; }
    const GLubyte* ver = glGetString(GL_VERSION);
    const GLubyte* sl = glGetString(GL_SHADING_LANGUAGE_VERSION);
    std::printf("OpenGL %s  GLSL %s\n", ver ? (const char*)ver : "(null)", sl ? (const char*)sl : "(null)");
    TryEnableGLDebug();
    PrintGLCaps();

    glViewport(0, 0, W, H);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glClearColor(0.10f, 0.11f, 0.14f, 1.0f);

    // --- shaders & program ---
    GLuint prog = LinkProgram(
        CompileShader(GL_VERTEX_SHADER, kVS, "VS"),
        CompileShader(GL_FRAGMENT_SHADER, kFS, "FS"));
    GLint uBones = glGetUniformLocation(prog, "uBones"); if (uBones < 0) uBones = glGetUniformLocation(prog, "uBones[0]");
    GLint uModel = glGetUniformLocation(prog, "uModel");
    GLint uVP = glGetUniformLocation(prog, "uViewProj");
    GLint uColor = glGetUniformLocation(prog, "uColor");
    if (uBones < 0 || uModel < 0 || uVP < 0 || uColor < 0) {
        std::fprintf(stderr, "[warn] uniform location(s): uBones=%d uModel=%d uViewProj=%d uColor=%d\n", uBones, uModel, uVP, uColor);
    }
    else {
        std::puts("[ok] uniforms located.");
    }

    // --- locate assets ---
    std::filesystem::path root = std::filesystem::current_path();
    if (const char* env = std::getenv("RF_ANIM_DIR")) root = env;
    if (argc > 1) root = argv[1];
    std::printf("[root] %s\n", root.string().c_str());

    auto skelPath = root / "Animations/AnimationLibrary_Godot_Standard/skeleton.ozz";
    auto clipsDir = root / "Animations/AnimationLibrary_Godot_Standard/clips";
    auto glbPath = root / "Animations/AnimationLibrary_Godot_Standard/superhuman_man.glb";

    // --- load skeleton + clips ---
    RF::RigPackage pkg;
    std::vector<std::pair<std::string, std::string>> nameToFile;
    if (std::filesystem::exists(clipsDir)) {
        std::vector<std::filesystem::path> files;
        for (auto& e : std::filesystem::directory_iterator(clipsDir))
            if (e.is_regular_file() && e.path().extension() == ".ozz") files.push_back(e.path());
        std::sort(files.begin(), files.end(), [](auto& a, auto& b) {return a.filename().string() < b.filename().string(); });
        const std::filesystem::path rel = "Animations/AnimationLibrary_Godot_Standard/clips";
        for (auto& p : files) nameToFile.emplace_back(p.stem().string(), (rel / p.filename()).string());
    }
    if (!pkg.load(root.string(), nameToFile, "Animations/AnimationLibrary_Godot_Standard/skeleton.ozz")) {
        std::fprintf(stderr, "!SUCCESS: RigPackage load failed.\n"); return 5;
    }
    else {
        std::printf("[ok] rig loaded: joints=%d soa=%d\n", pkg.rig.numJoints(), pkg.rig.numSoaJoints());
    }

    RF::Player player; std::vector<std::string> clipNames;
    for (size_t i = 0; i < pkg.bank.count(); ++i) {
        const auto* c = pkg.bank.getByIndex(i);
        if (c && c->num_tracks() == pkg.rig.numJoints()) clipNames.push_back(pkg.bank.names()[i]);
        else std::printf("[skip clip] %s (tracks=%d)\n", pkg.bank.names()[i].c_str(), c ? c->num_tracks() : -1);
    }
    if (clipNames.empty()) { std::fprintf(stderr, "!SUCCESS: No bindable clips.\n"); return 6; }
    size_t clipIndex = 0; player.bind(&pkg.rig, pkg.bank.get(clipNames[clipIndex])); player.setLoop(true);
    std::printf("[ok] bound clip '%s'\n", clipNames[clipIndex].c_str());

    // --- load GLB & build GL buffers ---
    CpuModel model;
    if (!LoadGLBToCpuModel(glbPath, pkg.rig.skeleton, model)) { std::fprintf(stderr, "!SUCCESS: GLB load failed\n"); return 7; }
    if (!model.loaded || model.parts.empty()) { std::fprintf(stderr, "!SUCCESS: no skinned parts\n"); return 8; }
    GLMesh glmesh; BuildGLFromCpu(model, glmesh);
    ValidateVertices(model.parts[0], model.jointCount, 12);

    // --- camera ---
    Vec3 camEye{ 0.0f, 1.4f, 8.0f }, camAt{ 0.0f, 1.1f, 0.0f }, camUp{ 0,1,0 };
    float fov = 65.0f;

    // --- toggles / debug state ---
    bool running = true, paused = false;
    float speed = 1.0f;
    bool safeDraw = true;        // start in Safe Draw (bypass skinning)
    bool useNodeWorld = true;    // start honoring GLB node transform
    bool useOzzInv = true;       // toggle OZZ vs GLB invBind
    bool depthOn = true, cullOn = false;
    int drawMode = 1;            // 1=Fill, 2=Wire, 3=Points
    bool printAabbEveryFrame = false;
    uint64_t perfFreq = SDL_GetPerformanceFrequency();
    uint64_t tPrev = SDL_GetPerformanceCounter();
    uint64_t frame = 0;

    // print help
    PrintHelp();

    // --- main loop ---
    while (running) {
        // events
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = false;
            else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                W = ev.window.data1; H = ev.window.data2; glViewport(0, 0, W, H);
                std::printf("[win] resize %dx%d\n", W, H);
            }
            else if (ev.type == SDL_KEYDOWN) {
                const SDL_Keycode k = ev.key.keysym.sym;
                if (k == SDLK_ESCAPE) running = false;
                if (k == SDLK_SPACE) { paused = !paused; std::printf("[toggle] paused=%d\n", paused); }
                if (k == SDLK_PERIOD) { clipIndex = (clipIndex + 1) % clipNames.size(); player.bind(&pkg.rig, pkg.bank.get(clipNames[clipIndex])); std::printf("[clip] -> %s\n", clipNames[clipIndex].c_str()); }
                if (k == SDLK_COMMA) { clipIndex = (clipIndex + clipNames.size() - 1) % clipNames.size(); player.bind(&pkg.rig, pkg.bank.get(clipNames[clipIndex])); std::printf("[clip] -> %s\n", clipNames[clipIndex].c_str()); }
                if (k == SDLK_MINUS) { speed = std::max(0.05f, speed - 0.1f); std::printf("[speed] %.2f\n", speed); }
                if (k == SDLK_EQUALS || k == SDLK_PLUS) { speed = std::min(4.0f, speed + 0.1f); std::printf("[speed] %.2f\n", speed); }

                if (k == SDLK_w) { camEye.z -= 0.5f; camAt.z -= 0.5f; }
                if (k == SDLK_s) { camEye.z += 0.5f; camAt.z += 0.5f; }
                if (k == SDLK_a) { camEye.x -= 0.5f; camAt.x -= 0.5f; }
                if (k == SDLK_d) { camEye.x += 0.5f; camAt.x += 0.5f; }
                if (k == SDLK_q) { camEye.y -= 0.3f; camAt.y -= 0.3f; }
                if (k == SDLK_e) { camEye.y += 0.3f; camAt.y += 0.3f; }
                if (k == SDLK_LEFT) { camAt.x -= 0.3f; }
                if (k == SDLK_RIGHT) { camAt.x += 0.3f; }
                if (k == SDLK_UP) { camAt.y += 0.3f; }
                if (k == SDLK_DOWN) { camAt.y -= 0.3f; }
                if (k == SDLK_r) { camEye = { 0.0f,1.4f,8.0f }; camAt = { 0.0f,1.1f,0.0f }; std::puts("[cam] reset"); }

                if (k == SDLK_b) { safeDraw = !safeDraw; std::printf("[toggle] SafeDraw=%d\n", safeDraw); }
                if (k == SDLK_n) { useNodeWorld = !useNodeWorld; std::printf("[toggle] useNodeWorld=%d\n", useNodeWorld); }
                if (k == SDLK_o) { useOzzInv = !useOzzInv; std::printf("[toggle] invBind=%s\n", useOzzInv ? "OZZ" : "GLB"); }

                if (k == SDLK_1) { drawMode = 1; glPolygonMode(GL_FRONT_AND_BACK, GL_FILL); std::puts("[mode] FILL"); }
                if (k == SDLK_2) { drawMode = 2; glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); std::puts("[mode] WIRE"); }
                if (k == SDLK_3) { drawMode = 3; std::puts("[mode] POINTS"); glPointSize(3.0f); }

                if (k == SDLK_d) { depthOn = !depthOn; if (depthOn) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); std::printf("[toggle] depth=%d\n", depthOn); }
                if (k == SDLK_c) { cullOn = !cullOn; if (cullOn) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); std::printf("[toggle] cull=%d\n", cullOn); }
                if (k == SDLK_p) { printAabbEveryFrame = !printAabbEveryFrame; std::printf("[toggle] print AABB per frame=%d\n", printAabbEveryFrame); }
                if (k == SDLK_h) { PrintHelp(); }
                if (k == SDLK_y) {
                    // Snap camera to first part's AABB in current (approx) world transform (bind AABB + nodeWorld)
                    if (!glmesh.parts.empty()) {
                        const CpuPart& cp = model.parts[0];
                        AABB a = ComputeBindAABB(cp);
                        Mat4 node = useNodeWorld ? FromOzz(cp.nodeWorld) : Identity();
                        AABB wA = TransformAABB(a, node);
                        Vec3 ctr{ (wA.min.x + wA.max.x) * 0.5f, (wA.min.y + wA.max.y) * 0.5f, (wA.min.z + wA.max.z) * 0.5f };
                        float dx = wA.max.x - wA.min.x, dy = wA.max.y - wA.min.y, dz = wA.max.z - wA.min.z;
                        float radius = std::max({ dx,dy,dz, 1.0f });
                        camAt = ctr;
                        camEye = { ctr.x, ctr.y + radius * 0.2f, ctr.z + radius * 2.5f };
                        std::puts("[cam] snapped to AABB");
                    }
                }
            }
        }

        uint64_t tNow = SDL_GetPerformanceCounter();
        float dt = float(double(tNow - tPrev) / double(perfFreq));
        tPrev = tNow;
        if (!paused) { player.setSpeed(speed); player.tick(std::min(dt, 1.0f / 30.0f)); }

        Mat4 V = LookAt(camEye, camAt, camUp);
        Mat4 P = Perspective(fov, (float)W / std::max(1, H), 0.05f, 2000.0f);
        Mat4 VP = Mul(P, V);

        // palette from player
        const ozz::math::Float4x4* pal = player.palette();
        if (!pal) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            SDL_GL_SwapWindow(win);
            continue;
        }

        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(prog);
        glUniform3f(uColor, 1.0f, 0.68f, 0.35f);
        glUniformMatrix4fv(uVP, 1, GL_FALSE, VP.m);

        const int MAX_BONES = 128;
        int bonesToUpload = std::min(model.jointCount, MAX_BONES);

        // Build and upload palette (or identity for Safe Draw)
        std::vector<float> boneMats; boneMats.resize((size_t)bonesToUpload * 16, 0.0f);

        uint64_t paletteHash = 0;

        for (size_t i = 0; i < glmesh.parts.size(); ++i) {
            const GLPart& gp = glmesh.parts[i];
            const CpuPart& cp = model.parts[i];
            const auto& invB = useOzzInv ? model.invBindOZZ
                : model.invBindGLB_slots[cp.skinSlot];

            if (!safeDraw) {
                // uBones[j] = model[j] * invBind[j]
                for (int j = 0; j < bonesToUpload; ++j) {
                    Mat4 Mmod = FromOzz(pal[j]);
                    Mat4 Minv; std::memcpy(Minv.m, &invB[j], sizeof(float) * 16);
                    Mat4 Ms = Mul(Mmod, Minv);
                    std::memcpy(&boneMats[(size_t)j * 16], Ms.m, sizeof(float) * 16);
                }
                paletteHash = fnv1a64(boneMats.data(), boneMats.size() * sizeof(float));
            }
            else {
                // Safe Draw: identity bones
                for (int j = 0; j < bonesToUpload; ++j)
                    std::memcpy(&boneMats[(size_t)j * 16], Identity().m, sizeof(float) * 16);
                paletteHash = 0xDEADBEEFDEADBEEFull;
            }

            glUniformMatrix4fv(uBones, bonesToUpload, GL_FALSE, boneMats.data());

            Mat4 M = useNodeWorld ? FromOzz(cp.nodeWorld) : Identity();
            glUniformMatrix4fv(uModel, 1, GL_FALSE, M.m);

            // Per-frame/per-part AABB diagnostics (bind-space AABB transformed by node)
            if (printAabbEveryFrame && (frame % 30 == 0 || frame < 10)) { // throttle
                AABB bind = ComputeBindAABB(cp);
                AABB worldA = TransformAABB(bind, M);
                PrintAABB("[part world]", worldA);
                std::printf("[debug] paletteHash=0x%016llx  bones=%d  mode=%s inv=%s\n",
                    (unsigned long long)paletteHash, bonesToUpload, safeDraw ? "SAFE" : "SKIN",
                    useOzzInv ? "OZZ" : "GLB");
            }

            glBindVertexArray(gp.vao);
            if (drawMode == 3) {
                glDrawElements(GL_POINTS, gp.indexCount, GL_UNSIGNED_INT, (const void*)0);
            }
            else {
                glDrawElements(GL_TRIANGLES, gp.indexCount, GL_UNSIGNED_INT, (const void*)0);
            }
        }

        glBindVertexArray(0);
        glUseProgram(0);
        CheckGLErr("end of frame");

        SDL_GL_SwapWindow(win);
        ++frame;
    }

    // cleanup
    for (auto& p : glmesh.parts) {
        if (p.ebo) glDeleteBuffers(1, &p.ebo);
        if (p.vbo) glDeleteBuffers(1, &p.vbo);
        if (p.vao) glDeleteVertexArrays(1, &p.vao);
    }
    if (prog) glDeleteProgram(prog);
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
