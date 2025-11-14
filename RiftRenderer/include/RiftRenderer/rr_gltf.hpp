// File: rr_gltf.hpp
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <array>

namespace rr {

    // ---------- Mesh / Skin / Animation containers ----------

    struct GLTFMeshPart {
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
    };

    struct GLTFMesh {
        std::vector<uint8_t>  vertices;   // interleaved stream
        std::vector<uint32_t> indices;    // u32 indices
        uint32_t              stride = 0; // bytes per-vertex
        std::vector<GLTFMeshPart> parts;
    };

    // Skinning info (node indices, inverse bind matrices (column-major), hierarchy parents)
    struct GLTFSkin {
        std::vector<int> joints;                      // node index per joint
        std::vector<std::array<float, 16>> invBind;    // row-major inverse bind per joint
        std::vector<int> nodeParent;                  // parent per node (size = total nodes)
    };

    struct GLTFAnimSampler {
        enum Target { T_Translation, T_Rotation, T_Scale } target = T_Translation;
        int node = -1;
        std::vector<float> times;                     // seconds
        std::vector<std::array<float, 3>> T;           // translations
        std::vector<std::array<float, 4>> R;           // rotations (x,y,z,w, normalized)
        std::vector<std::array<float, 3>> S;           // scales
    };

    struct GLTFAnim {
        float duration = 0.f;                         // seconds
        std::vector<GLTFAnimSampler> channels;        // per-channel sampler
    };

    struct GLTFScene {
        GLTFMesh mesh;
        GLTFSkin skin;
        GLTFAnim anim;     // optional, may be empty
        int skinRootNode = -1;
    };

    // ---------- CPU pose used to build palette ----------

    struct  Pose {
        // local/global column-major matrices per node in the scene graph (size = skin.nodeParent.size())
        std::vector<std::array<float, 16>> local;
        std::vector<std::array<float, 16>> global;
    };

    // ---------- API ----------

    // Load a .glb file from disk into scene (mesh+skin+first animation if present).
    // path: UTF-16 on Windows. Returns true on success; 'err' (if non-null) receives a brief message on failure.
    bool LoadGLB(const std::wstring& path, GLTFScene& out, std::string* err = nullptr);

    // Build bind pose (identity TRS for all nodes) into 'pose'.
    void BuildBindPose(const GLTFScene& sc, Pose& p);

    // Sample the first animation at time 't' (seconds) into 'pose.local'.
    void SampleAnim(const GLTFScene& sc, float t, Pose& p);

    // Compute 'pose.global' from 'pose.local' using the hierarchy in sc.skin.nodeParent.
    void ComputeGlobals(const GLTFSkin& skin, Pose& p);

    // Build the skinning palette as (boneWorld * inverseBindPose) per joint (column-major).
    void BuildPaletteB2(const GLTFScene& sc, const Pose& p, std::vector<std::array<float, 16>>& palette);

    // Optional: row-major 4x4 matrix multiply (out = A * B)
    void Mul(const std::array<float, 16>& A, const std::array<float, 16>& B, std::array<float, 16>& out);

} // namespace rr
