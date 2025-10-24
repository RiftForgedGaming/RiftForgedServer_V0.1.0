// rr_gltf.cpp — minimal GLB loader (mesh + skin + anim) for RiftRenderer
// Produces interleaved VB (pos,nrm,uv,idx[4] u32, w[4] f32) and u32 IB
// Builds node hierarchy, inverse bind poses (row-major), and simple animation sampling
// CPU pose -> palette: boneWorld * inverseBind (row-major)

#include "pch.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>

// ---- cgltf (single-header) ----
#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf.h"

// ---- public header ----
#include "../../include/RiftRenderer/rr_gltf.hpp"

namespace rr {

    // ====================== row-major math helpers ======================

    static inline void MatIdentity(std::array<float, 16>& M) {
        M = { 1,0,0,0,
             0,1,0,0,
             0,0,1,0,
             0,0,0,1 };
    }

    static inline void MatMul(const std::array<float, 16>& A, const std::array<float, 16>& B, std::array<float, 16>& O) {
        // O = A * B (row-major)
        O[0] = A[0] * B[0] + A[1] * B[4] + A[2] * B[8] + A[3] * B[12];
        O[1] = A[0] * B[1] + A[1] * B[5] + A[2] * B[9] + A[3] * B[13];
        O[2] = A[0] * B[2] + A[1] * B[6] + A[2] * B[10] + A[3] * B[14];
        O[3] = A[0] * B[3] + A[1] * B[7] + A[2] * B[11] + A[3] * B[15];

        O[4] = A[4] * B[0] + A[5] * B[4] + A[6] * B[8] + A[7] * B[12];
        O[5] = A[4] * B[1] + A[5] * B[5] + A[6] * B[9] + A[7] * B[13];
        O[6] = A[4] * B[2] + A[5] * B[6] + A[6] * B[10] + A[7] * B[14];
        O[7] = A[4] * B[3] + A[5] * B[7] + A[6] * B[11] + A[7] * B[15];

        O[8] = A[8] * B[0] + A[9] * B[4] + A[10] * B[8] + A[11] * B[12];
        O[9] = A[8] * B[1] + A[9] * B[5] + A[10] * B[9] + A[11] * B[13];
        O[10] = A[8] * B[2] + A[9] * B[6] + A[10] * B[10] + A[11] * B[14];
        O[11] = A[8] * B[3] + A[9] * B[7] + A[10] * B[11] + A[11] * B[15];

        O[12] = A[12] * B[0] + A[13] * B[4] + A[14] * B[8] + A[15] * B[12];
        O[13] = A[12] * B[1] + A[13] * B[5] + A[14] * B[9] + A[15] * B[13];
        O[14] = A[12] * B[2] + A[13] * B[6] + A[14] * B[10] + A[15] * B[14];
        O[15] = A[12] * B[3] + A[13] * B[7] + A[14] * B[11] + A[15] * B[15];
    }

    static inline void QuatNormalize(std::array<float, 4>& q) {
        float s = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (s > 1e-8f) { float is = 1.0f / s; q[0] *= is; q[1] *= is; q[2] *= is; q[3] *= is; }
        else { q = { 0,0,0,1 }; }
    }

    static inline void QuatSlerp(const std::array<float, 4>& a, const std::array<float, 4>& b, float t, std::array<float, 4>& out) {
        float ax = a[0], ay = a[1], az = a[2], aw = a[3];
        float bx = b[0], by = b[1], bz = b[2], bw = b[3];
        float cosTheta = ax * bx + ay * by + az * bz + aw * bw;
        std::array<float, 4> bb = { bx,by,bz,bw };
        if (cosTheta < 0.0f) { cosTheta = -cosTheta; bb = { -bx,-by,-bz,-bw }; }

        float k0, k1;
        if (1.f - cosTheta > 1e-6f) {
            float theta = std::acos(cosTheta);
            float s = 1.0f / std::sin(theta);
            k0 = std::sin((1.0f - t) * theta) * s;
            k1 = std::sin(t * theta) * s;
        }
        else { k0 = 1.0f - t; k1 = t; }

        out[0] = k0 * ax + k1 * bb[0];
        out[1] = k0 * ay + k1 * bb[1];
        out[2] = k0 * az + k1 * bb[2];
        out[3] = k0 * aw + k1 * bb[3];
        QuatNormalize(out);
    }

    static inline void TRS(const std::array<float, 3>& T,
        const std::array<float, 4>& R,   // x,y,z,w
        const std::array<float, 3>& S,
        std::array<float, 16>& M)
    {
        // Row-major: M = T * R * S
        float x = R[0], y = R[1], z = R[2], w = R[3];
        float xx = x * x, yy = y * y, zz = z * z;
        float xy = x * y, xz = x * z, yz = y * z;
        float wx = w * x, wy = w * y, wz = w * z;

        float sx = S[0], sy = S[1], sz = S[2];

        M[0] = (1 - 2 * (yy + zz)) * sx; M[1] = (2 * (xy - wz)) * sx;   M[2] = (2 * (xz + wy)) * sx;   M[3] = 0;
        M[4] = (2 * (xy + wz)) * sy; M[5] = (1 - 2 * (xx + zz)) * sy;   M[6] = (2 * (yz - wx)) * sy;   M[7] = 0;
        M[8] = (2 * (xz - wy)) * sz; M[9] = (2 * (yz + wx)) * sz;   M[10] = (1 - 2 * (xx + yy)) * sz;   M[11] = 0;
        M[12] = T[0];             M[13] = T[1];               M[14] = T[2];               M[15] = 1;
    }

    static inline void Lerp3(const std::array<float, 3>& a, const std::array<float, 3>& b, float t, std::array<float, 3>& o) {
        o[0] = a[0] + (b[0] - a[0]) * t; o[1] = a[1] + (b[1] - a[1]) * t; o[2] = a[2] + (b[2] - a[2]) * t;
    }

    static float FindInterpT(const std::vector<float>& times, float time, size_t& i0, size_t& i1) {
        if (times.empty()) { i0 = i1 = 0; return 0.f; }
        if (time <= times.front()) { i0 = i1 = 0; return 0.f; }
        if (time >= times.back()) { i0 = i1 = times.size() - 1; return 0.f; }
        size_t lo = 0, hi = times.size() - 1;
        while (hi - lo > 1) { size_t mid = (lo + hi) / 2; (times[mid] <= time) ? lo = mid : hi = mid; }
        i0 = lo; i1 = hi;
        float t0 = times[i0], t1 = times[i1];
        return (t1 > t0) ? (time - t0) / (t1 - t0) : 0.f;
    }

    // ====================== cgltf helpers ======================

    static bool ReadAccessorFloatN(const cgltf_accessor* acc, std::vector<float>& out, int comps) {
        if (!acc) return false;
        size_t count = acc->count;
        out.resize(count * comps);
        for (size_t i = 0; i < count; i++) {
            float tmp[16] = { 0 };
            cgltf_accessor_read_float(acc, i, tmp, comps);
            for (int c = 0; c < comps; c++) out[i * comps + c] = tmp[c];
        }
        return true;
    }

    static bool ReadIndicesU32(const cgltf_accessor* acc, std::vector<uint32_t>& out) {
        if (!acc) return false;
        out.resize(acc->count);
        for (size_t i = 0; i < acc->count; i++) {
            cgltf_uint tmp = 0;
            cgltf_accessor_read_uint(acc, i, &tmp, 1);
            out[i] = (uint32_t)tmp;
        }
        return true;
    }

    static bool ReadJoints4U32(const cgltf_accessor* acc, std::vector<uint32_t>& outU32x4) {
        if (!acc) return false;
        outU32x4.resize(acc->count * 4);
        for (size_t i = 0; i < acc->count; i++) {
            cgltf_uint j[4] = { 0,0,0,0 };
            cgltf_accessor_read_uint(acc, i, j, 4);
            outU32x4[i * 4 + 0] = (uint32_t)j[0];
            outU32x4[i * 4 + 1] = (uint32_t)j[1];
            outU32x4[i * 4 + 2] = (uint32_t)j[2];
            outU32x4[i * 4 + 3] = (uint32_t)j[3];
        }
        return true;
    }

    static bool ReadWeights4F32(const cgltf_accessor* acc, std::vector<float>& outF32x4) {
        if (!acc) return false;
        outF32x4.resize(acc->count * 4);
        for (size_t i = 0; i < acc->count; i++) {
            float w[4] = { 0,0,0,0 };
            cgltf_accessor_read_float(acc, i, w, 4);
            float s = w[0] + w[1] + w[2] + w[3];
            if (s > 1e-6f) { float is = 1.0f / s; for (int k = 0; k < 4; k++) w[k] *= is; }
            outF32x4[i * 4 + 0] = w[0]; outF32x4[i * 4 + 1] = w[1]; outF32x4[i * 4 + 2] = w[2]; outF32x4[i * 4 + 3] = w[3];
        }
        return true;
    }

    // ====================== LoadGLB ======================

    bool LoadGLB(const std::wstring& pathW, GLTFScene& out, std::string* err) {
        // naive UTF-16 → UTF-8 (OK for ASCII paths)
        std::string path(pathW.begin(), pathW.end());

        cgltf_options options{}; cgltf_data* data = nullptr;
        cgltf_result res = cgltf_parse_file(&options, path.c_str(), &data);
        if (res != cgltf_result_success) { if (err) *err = "cgltf_parse_file failed"; return false; }
        res = cgltf_load_buffers(&options, data, path.c_str());
        if (res != cgltf_result_success) { if (err) *err = "cgltf_load_buffers failed"; cgltf_free(data); return false; }
        cgltf_validate(data);

        // choose first mesh/primitive
        if (data->meshes_count == 0) { if (err) *err = "no meshes"; cgltf_free(data); return false; }
        // Instead of: const cgltf_mesh* mesh = &data->meshes[0]; const cgltf_primitive* prim = &mesh->primitives[0];
       // Use:
        const cgltf_mesh* mesh = nullptr;
        const cgltf_primitive* prim = nullptr;
        size_t bestCount = 0;
        for (size_t m = 0; m < data->meshes_count; ++m) {
            const cgltf_mesh* mm = &data->meshes[m];
            for (size_t p = 0; p < mm->primitives_count; ++p) {
                const cgltf_primitive* pp = &mm->primitives[p];
                if (!pp->indices) continue;
                size_t count = pp->indices->count;
                if (count > bestCount) { bestCount = count; mesh = mm; prim = pp; }
            }
        }
        if (!mesh || !prim) { if (err) *err = "no indexed primitives"; cgltf_free(data); return false; }


        // attributes
        const cgltf_accessor* aPos = nullptr, * aNrm = nullptr, * aUV0 = nullptr, * aJoints = nullptr, * aWeights = nullptr, * aIndices = prim->indices;
        for (size_t i = 0; i < prim->attributes_count; i++) {
            const auto& att = prim->attributes[i];
            if (att.type == cgltf_attribute_type_position) aPos = att.data;
            else if (att.type == cgltf_attribute_type_normal) aNrm = att.data;
            else if (att.type == cgltf_attribute_type_texcoord && att.index == 0) aUV0 = att.data;
            else if (att.type == cgltf_attribute_type_joints && att.index == 0) aJoints = att.data;
            else if (att.type == cgltf_attribute_type_weights && att.index == 0) aWeights = att.data;
        }
        if (!aPos || !aNrm || !aUV0 || !aJoints || !aWeights || !aIndices) { if (err) *err = "missing attributes"; cgltf_free(data); return false; }

        // read attribs
        std::vector<float> pos, nrm, uv, w4; std::vector<uint32_t> joints4;
        ReadAccessorFloatN(aPos, pos, 3);
        ReadAccessorFloatN(aNrm, nrm, 3);
        ReadAccessorFloatN(aUV0, uv, 2);
        ReadJoints4U32(aJoints, joints4);
        ReadWeights4F32(aWeights, w4);

        // interleave: pos(12) nrm(12) uv(8) joints(16) weights(16) = 64
        const size_t vcount = aPos->count;
        out.mesh.stride = 64;
        out.mesh.vertices.resize(vcount * out.mesh.stride);
        auto writeV = [&](size_t i, const float* P, const float* N, const float* T, const uint32_t* J, const float* W) {
            uint8_t* dst = out.mesh.vertices.data() + i * out.mesh.stride;
            std::memcpy(dst + 0, P, 12);
            std::memcpy(dst + 12, N, 12);
            std::memcpy(dst + 24, T, 8);
            std::memcpy(dst + 32, J, 16);
            std::memcpy(dst + 48, W, 16);
            };
        for (size_t i = 0; i < vcount; i++) {
            writeV(i, &pos[i * 3], &nrm[i * 3], &uv[i * 2], &joints4[i * 4], &w4[i * 4]);
        }

        // indices
        ReadIndicesU32(aIndices, out.mesh.indices);
        out.mesh.parts.clear();
        out.mesh.parts.push_back({ 0u, (uint32_t)out.mesh.indices.size() });

        // skin
        if (data->skins_count == 0) { if (err) *err = "no skin"; cgltf_free(data); return false; }
        const cgltf_skin* skin = &data->skins[0];
        const size_t jc = skin->joints_count;
        out.skin.joints.resize(jc);
        for (size_t j = 0; j < jc; j++) out.skin.joints[j] = (int)(skin->joints[j] - data->nodes);

        const int nodeCount = (int)data->nodes_count;
        out.skin.nodeParent.assign(nodeCount, -1);
        for (int n = 0; n < nodeCount; n++) if (data->nodes[n].parent)
            out.skin.nodeParent[n] = (int)(data->nodes[n].parent - data->nodes);

        // inverseBindMatrices col-major -> store row-major
        out.skin.invBind.resize(jc);
        if (skin->inverse_bind_matrices && skin->inverse_bind_matrices->count >= jc) {
            for (size_t j = 0; j < jc; j++) {
                float cm[16] = { 0 };
                cgltf_accessor_read_float(skin->inverse_bind_matrices, j, cm, 16);
                out.skin.invBind[j] = {
                    cm[0], cm[4], cm[8],  cm[12],
                    cm[1], cm[5], cm[9],  cm[13],
                    cm[2], cm[6], cm[10], cm[14],
                    cm[3], cm[7], cm[11], cm[15]
                };
            }
        }
        else {
            for (size_t j = 0; j < jc; j++) MatIdentity(out.skin.invBind[j]);
        }

        // animation (optional)
        out.anim.channels.clear();
        out.anim.duration = 0.f;
        if (data->animations_count > 0) {
            const cgltf_animation* a = &data->animations[0];
            for (size_t c = 0; c < a->channels_count; c++) {
                const cgltf_animation_channel& ch = a->channels[c];
                if (!ch.target_node || !ch.sampler) continue;

                GLTFAnimSampler s{}; s.node = (int)(ch.target_node - data->nodes);

                // times
                {
                    std::vector<float> times; ReadAccessorFloatN(ch.sampler->input, times, 1);
                    s.times = std::move(times);
                    if (!s.times.empty()) out.anim.duration = std::max(out.anim.duration, s.times.back());
                }

                // values
                const cgltf_accessor* accV = ch.sampler->output;
                if (ch.target_path == cgltf_animation_path_type_translation) {
                    s.target = GLTFAnimSampler::T_Translation;
                    std::vector<float> vals; ReadAccessorFloatN(accV, vals, 3);
                    s.T.resize(vals.size() / 3);
                    for (size_t i = 0; i < s.T.size(); ++i) s.T[i] = { vals[i * 3 + 0], vals[i * 3 + 1], vals[i * 3 + 2] };
                }
                else if (ch.target_path == cgltf_animation_path_type_rotation) {
                    s.target = GLTFAnimSampler::T_Rotation;
                    std::vector<float> vals; ReadAccessorFloatN(accV, vals, 4);
                    s.R.resize(vals.size() / 4);
                    for (size_t i = 0; i < s.R.size(); ++i) {
                        std::array<float, 4> q{ vals[i * 4 + 0],vals[i * 4 + 1],vals[i * 4 + 2],vals[i * 4 + 3] };
                        QuatNormalize(q);
                        s.R[i] = q;
                    }
                }
                else if (ch.target_path == cgltf_animation_path_type_scale) {
                    s.target = GLTFAnimSampler::T_Scale;
                    std::vector<float> vals; ReadAccessorFloatN(accV, vals, 3);
                    s.S.resize(vals.size() / 3);
                    for (size_t i = 0; i < s.S.size(); ++i) s.S[i] = { vals[i * 3 + 0], vals[i * 3 + 1], vals[i * 3 + 2] };
                }
                else {
                    continue;
                }

                out.anim.channels.push_back(std::move(s));
            }
        }

        cgltf_free(data);
        return true;
    }

    // ====================== Pose utilities ======================

    void BuildBindPose(const GLTFScene& sc, Pose& p) {
        const int N = (int)sc.skin.nodeParent.size();
        p.local.assign(N, {}); p.global.assign(N, {});
        for (int i = 0; i < N; i++) { MatIdentity(p.local[i]); MatIdentity(p.global[i]); }
    }

    void SampleAnim(const GLTFScene& sc, float t, Pose& p) {
        const int N = (int)sc.skin.nodeParent.size();
        if ((int)p.local.size() != N) p.local.assign(N, {});
        for (int i = 0; i < N; i++) MatIdentity(p.local[i]);

        struct Accum { bool hasT = false, hasR = false, hasS = false; std::array<float, 3> T{ 0,0,0 }; std::array<float, 4> R{ 0,0,0,1 }; std::array<float, 3> S{ 1,1,1 }; };
        std::vector<Accum> a(N);

        for (const auto& ch : sc.anim.channels) {
            if (ch.node < 0 || ch.node >= N || ch.times.empty()) continue;
            size_t i0 = 0, i1 = 0; float tt = FindInterpT(ch.times, t, i0, i1);

            if (ch.target == GLTFAnimSampler::T_Translation && !ch.T.empty()) {
                const auto& v0 = ch.T[std::min(i0, ch.T.size() - 1)];
                const auto& v1 = ch.T[std::min(i1, ch.T.size() - 1)];
                std::array<float, 3> v{}; Lerp3(v0, v1, tt, v);
                a[ch.node].T = v; a[ch.node].hasT = true;
            }
            else if (ch.target == GLTFAnimSampler::T_Rotation && !ch.R.empty()) {
                const auto& q0 = ch.R[std::min(i0, ch.R.size() - 1)];
                const auto& q1 = ch.R[std::min(i1, ch.R.size() - 1)];
                std::array<float, 4> q{}; QuatSlerp(q0, q1, tt, q);
                a[ch.node].R = q; a[ch.node].hasR = true;
            }
            else if (ch.target == GLTFAnimSampler::T_Scale && !ch.S.empty()) {
                const auto& s0 = ch.S[std::min(i0, ch.S.size() - 1)];
                const auto& s1 = ch.S[std::min(i1, ch.S.size() - 1)];
                std::array<float, 3> v{}; Lerp3(s0, s1, tt, v);
                a[ch.node].S = v; a[ch.node].hasS = true;
            }
        }

        for (int n = 0; n < N; n++) {
            std::array<float, 3> T{ 0,0,0 }; std::array<float, 4> R{ 0,0,0,1 }; std::array<float, 3> S{ 1,1,1 };
            if (a[n].hasT) T = a[n].T;
            if (a[n].hasR) R = a[n].R;
            if (a[n].hasS) S = a[n].S;
            TRS(T, R, S, p.local[n]);
        }
    }

    void ComputeGlobals(const GLTFSkin& skin, Pose& p) {
        const int N = (int)skin.nodeParent.size();
        if ((int)p.global.size() != N) p.global.resize(N);
        for (int n = 0; n < N; n++) {
            int parent = skin.nodeParent[n];
            if (parent >= 0) MatMul(p.global[parent], p.local[n], p.global[n]);
            else             p.global[n] = p.local[n];
        }
    }

    void BuildPaletteB2(const GLTFScene& sc, const Pose& p, std::vector<std::array<float, 16>>& palette) {
        const size_t J = sc.skin.joints.size();
        palette.resize(J);
        for (size_t j = 0; j < J; j++) {
            int node = sc.skin.joints[j];
            MatMul(p.global[node], sc.skin.invBind[j], palette[j]); // row-major: boneWorld * inverseBind
        }
    }

    // Optional: expose MatMul as Mul
    void Mul(const std::array<float, 16>& A, const std::array<float, 16>& B, std::array<float, 16>& out) { MatMul(A, B, out); }

} // namespace rr
