#pragma once
#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <bx/math.h>
#include <vector>
#include <string>
#include <filesystem>

namespace RF {

    struct SkinnedVertex {
        float px, py, pz;
        float nx, ny, nz;
        uint16_t bi[4]; // bone indices
        float    bw[4]; // bone weights
        float    u, v;
    };

    struct StaticIndex { uint32_t i; };

    struct MeshCpu {
        std::vector<SkinnedVertex> vertices;
        std::vector<uint32_t>      indices;
        uint16_t                   maxJoints = 0;
    };

    // Minimal shader program holder
    struct Program {
        bgfx::ProgramHandle handle = BGFX_INVALID_HANDLE;
        bgfx::ShaderHandle  vs = BGFX_INVALID_HANDLE;
        bgfx::ShaderHandle  fs = BGFX_INVALID_HANDLE;
        void destroy();
    };
    struct GfxHandles {
        bgfx::VertexLayout layout{};
        bgfx::DynamicVertexBufferHandle vbo = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle          ibo = BGFX_INVALID_HANDLE;
        bgfx::ProgramHandle              prog = BGFX_INVALID_HANDLE;
    };

    // Create a dynamic VBO sized to N vertices (we’ll upload full SkinnedVertex blobs).
    bool CreateMeshBuffers(uint32_t numVertices,
        const uint32_t* indices, uint32_t indexCount,
        bgfx::VertexLayout&& layout,
        GfxHandles& out);

    // Per-frame upload of skinned vertices into the dynamic VBO.
    void UpdateSkinnedVertices(const GfxHandles& gh,
        const void* vertices, uint32_t numVertices, uint32_t strideBytes);

    struct Camera {
        float view[16];
        float proj[16];
        float eye[3] = { 0.f, 1.6f, -3.f };
        float at[3] = { 0.f, 1.6f,  0.f };
        float up[3] = { 0.f, 1.f,   0.f };
        float fovY = 60.f;
        float znear = 0.05f;
        float zfar = 200.f;
    };

    bool  GfxInit(void* platformWindowHandle, uint32_t width, uint32_t height);
    void  GfxShutdown();

    bool  CreateMeshBuffers(const MeshCpu& mesh, GfxHandles& out);
    void  DestroyMeshBuffers(GfxHandles& gh);
    bool  CreateProgram(const uint8_t* vsData, uint32_t vsSize,
        const uint8_t* fsData, uint32_t fsSize,
        Program& out);

    void  CameraBuild(Camera& cam, float aspect);
    void  BeginFrame(uint16_t viewId, uint32_t clearRGBA);
    void  DrawMeshCPU(uint16_t viewId, const Camera& cam, GfxHandles& gh);

    // CPU skin: apply palette to vertices into dynamic VBO
    //   palette3x4 = joints * 12 floats (row-major)
    void  CpuSkinVertices(const MeshCpu& mesh,
        const std::vector<float>& palette3x4,
        std::vector<SkinnedVertex>& out);

} // namespace RF
