#include "../../include/RiftBGFX/RiftBGFX.hpp"
#include <bgfx/embedded_shader.h>
#include <cstring>

namespace RF {

    static bgfx::RendererType::Enum s_type = bgfx::RendererType::Count;

    bool GfxInit(void* hwnd, uint32_t width, uint32_t height) {
        bgfx::Init init;
#if BX_PLATFORM_WINDOWS
        init.platformData.nwh = hwnd;
#endif
        init.type = bgfx::RendererType::Count; // auto
        init.resolution.width = width;
        init.resolution.height = height;
        init.resolution.reset = BGFX_RESET_VSYNC;
        if (!bgfx::init(init)) return false;
        s_type = bgfx::getRendererType();
        bgfx::setViewClear(0, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x303030ff, 1.0f, 0);
        bgfx::setViewRect(0, 0, 0, width, height);
        return true;
    }

    void GfxShutdown() { bgfx::shutdown(); }

    void Program::destroy() {
        if (handle.idx != bgfx::kInvalidHandle) bgfx::destroy(handle);
        if (vs.idx != bgfx::kInvalidHandle) bgfx::destroy(vs);
        if (fs.idx != bgfx::kInvalidHandle) bgfx::destroy(fs);
        handle = BGFX_INVALID_HANDLE; vs = fs = BGFX_INVALID_HANDLE;
    }

    bool CreateProgram(const uint8_t* vsData, uint32_t vsSize,
        const uint8_t* fsData, uint32_t fsSize,
        Program& out)
    {
        out.vs = bgfx::createShader(bgfx::makeRef(vsData, vsSize));
        out.fs = bgfx::createShader(bgfx::makeRef(fsData, fsSize));
        out.handle = bgfx::createProgram(out.vs, out.fs, true /*destroy shaders*/);
        return bgfx::isValid(out.handle);
    }

    bool CreateMeshBuffers(uint32_t numVertices,
        const uint32_t* indices, uint32_t indexCount,
        bgfx::VertexLayout&& layout,
        GfxHandles& out)
    {
        out.layout = layout;

        // Create a dynamic VBO with N vertices (not bytes!). Allow resize if available.
        uint16_t flags = 0;
#ifdef BGFX_BUFFER_ALLOW_RESIZE
        flags |= BGFX_BUFFER_ALLOW_RESIZE;
#endif
        out.vbo = bgfx::createDynamicVertexBuffer(numVertices, out.layout, flags);

        out.ibo = bgfx::createIndexBuffer(
            bgfx::makeRef(indices, indexCount * sizeof(uint32_t)),
            BGFX_BUFFER_INDEX32
        );

        return bgfx::isValid(out.vbo) && bgfx::isValid(out.ibo);
    }

    void UpdateSkinnedVertices(const GfxHandles& gh,
        const void* vertices, uint32_t numVertices, uint32_t strideBytes)
    {
        // Upload the whole buffer each frame. (If you want partials, adjust startVertex/num.)
        const uint32_t bytes = numVertices * strideBytes;
        bgfx::update(gh.vbo, 0, bgfx::copy(vertices, bytes));
    }

    void DestroyMeshBuffers(GfxHandles& gh) {
        if (bgfx::isValid(gh.vbo)) bgfx::destroy(gh.vbo);
        if (bgfx::isValid(gh.ibo)) bgfx::destroy(gh.ibo);
        gh.prog.destroy();
    }

    void CameraBuild(Camera& cam, float aspect) {
        bx::mtxLookAt(cam.view, bx::Vec3{ cam.eye[0], cam.eye[1], cam.eye[2] },
            bx::Vec3{ cam.at[0], cam.at[1], cam.at[2] },
            bx::Vec3{ cam.up[0], cam.up[1], cam.up[2] });
        bx::mtxProj(cam.proj, cam.fovY, aspect, cam.znear, cam.zfar,
            bgfx::getCaps()->homogeneousDepth);
    }

    void BeginFrame(uint16_t viewId, uint32_t clearRGBA) {
        bgfx::setViewClear(viewId, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, clearRGBA, 1.0f, 0);
        // viewport is set on init; set again on resize elsewhere
        bgfx::touch(viewId);
    }

    void DrawMeshCPU(uint16_t viewId, const Camera& cam, GfxHandles& gh) {
        float mtxI[16]; bx::mtxIdentity(mtxI);
        bgfx::setTransform(mtxI);
        bgfx::setViewTransform(viewId, cam.view, cam.proj);
        bgfx::setVertexBuffer(0, gh.vbo);
        bgfx::setIndexBuffer(gh.ibo);
        bgfx::setState(BGFX_STATE_DEFAULT | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
        bgfx::submit(viewId, gh.prog.handle);
    }

    static inline void mul3x4(float out[3], const float m[12], const float p[3]) {
        // row-major 3x4 * vec3 (assume implicit w=1)
        out[0] = m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3];
        out[1] = m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7];
        out[2] = m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11];
    }

    void CpuSkinVertices(const MeshCpu& mesh,
        const std::vector<float>& palette3x4,
        std::vector<SkinnedVertex>& out)
    {
        out = mesh.vertices; // copy all attribs/UVs/skindata; we’ll overwrite pos/norm

        for (size_t v = 0; v < out.size(); ++v) {
            const SkinnedVertex& sv = mesh.vertices[v];

            // position
            float p[3] = { sv.px, sv.py, sv.pz };
            float skinnedP[3] = { 0,0,0 };
            for (int k = 0; k < 4; ++k) {
                const float w = sv.bw[k];
                if (w <= 0.0f) continue;
                const uint16_t j = sv.bi[k];
                const float* M = &palette3x4[j * 12];
                float tmp[3];
                mul3x4(tmp, M, p);
                skinnedP[0] += tmp[0] * w;
                skinnedP[1] += tmp[1] * w;
                skinnedP[2] += tmp[2] * w;
            }
            out[v].px = skinnedP[0];
            out[v].py = skinnedP[1];
            out[v].pz = skinnedP[2];

            // normal (transform by upper 3x3, ignore translation). Re-normalize.
            float n[3] = { sv.nx, sv.ny, sv.nz };
            float skinnedN[3] = { 0,0,0 };
            for (int k = 0; k < 4; ++k) {
                const float w = sv.bw[k];
                if (w <= 0.0f) continue;
                const uint16_t j = sv.bi[k];
                const float* M = &palette3x4[j * 12];
                float tmp[3] = {
                    M[0] * n[0] + M[1] * n[1] + M[2] * n[2],
                    M[4] * n[0] + M[5] * n[1] + M[6] * n[2],
                    M[8] * n[0] + M[9] * n[1] + M[10] * n[2],
                };
                skinnedN[0] += tmp[0] * w;
                skinnedN[1] += tmp[1] * w;
                skinnedN[2] += tmp[2] * w;
            }
            // normalize
            const float len = bx::sqrt(skinnedN[0] * skinnedN[0] + skinnedN[1] * skinnedN[1] + skinnedN[2] * skinnedN[2]) + 1e-20f;
            out[v].nx = skinnedN[0] / len;
            out[v].ny = skinnedN[1] / len;
            out[v].nz = skinnedN[2] / len;
        }

        // push into dynamic VBO
        bgfx::update( // NOTE: assumes layout matches first 8 floats (pos/normal) + uv at end.
            // We’re uploading full SkinnedVertex so layout must match CreateMeshBuffers.
            // If you want a compact runtime layout, split a CPU-only struct vs GPU struct.
            // For bring-up, keep them the same.
            bgfx::dynamicVertexBufferHandleFromId(0xffff),  // <- we'll pass real handle at call site
            0,
            bgfx::copy(out.data(), uint32_t(out.size() * sizeof(SkinnedVertex)))
        );
    }

} // namespace RF
