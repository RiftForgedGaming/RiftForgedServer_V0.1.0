// RiftRenderBench.cpp — minimal GLTF skinning bench for RiftRenderer (static lib)
// Keys: Space(play/pause)  ←/→ (step)  +/- (speed)  1..9 (switch clip)  Esc (quit)

// RiftRenderBench.cpp — minimal GLTF skinning bench for RiftRenderer (static lib)
// Keys: Space(play/pause)  ←/→ (step)  +/- (speed)  1..9 (switch clip)  Esc (quit)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Kernel32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

#include <cstdio>
#include <cstdint>
#include <vector>
#include <string>
#include <array>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cassert>
#include <cstring>

#include <DirectXMath.h>
using namespace DirectX;

#include "../../include/RiftRenderer/rr_renderer.hpp"
#include "../../include/RiftRenderer/rr_device.hpp"
#include "../../include/RiftRenderer/rr_types.hpp"
#include "../../include/RiftRenderer/rr_shader.hpp"
#include "../../include/RiftRenderer/rr_buffer.hpp"
#include "../../include/RiftRenderer/rr_pipeline.hpp"
#include "../../include/RiftRenderer/rr_command.hpp"
#include "../../include/RiftRenderer/rr_texture.hpp"
#include "../../include/RiftRenderer/rr_gltf.hpp"

namespace rr { RR_API Result WIC_Load_RGBA8(Device*, const wchar_t*, Texture2D**, Sampler**); }

static void ensure_console() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    FILE* f = nullptr; freopen_s(&f, "CONOUT$", "w", stdout); freopen_s(&f, "CONOUT$", "w", stderr);
}

static HWND make_hwnd(HINSTANCE hi, int w, int h) {
    WNDCLASS wc{}; wc.hInstance = hi; wc.lpszClassName = L"RiftBenchWnd";
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l)->LRESULT {
        if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
        if (m == WM_KEYDOWN && w == VK_ESCAPE) { DestroyWindow(h); return 0; }
        return DefWindowProc(h, m, w, l);
        };
    RegisterClass(&wc);
    DWORD ws = WS_OVERLAPPEDWINDOW; RECT r{ 0,0,w,h }; AdjustWindowRect(&r, ws, FALSE);
    return CreateWindow(wc.lpszClassName, L"RiftRenderer — Skinned GLTF Bench", ws | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, hi, nullptr);
}

static void pump(bool& running) {
    MSG msg{};
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) running = false;
        TranslateMessage(&msg); DispatchMessage(&msg);
    }
}

static std::vector<uint8_t> load_file(const wchar_t* path) {
    std::vector<uint8_t> bytes; FILE* fp = nullptr; _wfopen_s(&fp, path, L"rb"); if (!fp) return bytes;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    bytes.resize((size_t)sz); fread(bytes.data(), 1, bytes.size(), fp); fclose(fp); return bytes;
}

static inline void transpose_in_place(std::array<float, 16>& m) {
    XMFLOAT4X4 f; std::memcpy(&f, m.data(), sizeof(f));
    XMMATRIX M = XMLoadFloat4x4(&f);
    XMStoreFloat4x4(&f, XMMatrixTranspose(M));
    std::memcpy(m.data(), &f, sizeof(f));
}

static std::array<float, 16> mul_row(const std::array<float, 16>& A, const std::array<float, 16>& B) {
    std::array<float, 16> O{};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c)
        O[r * 4 + c] = A[r * 4 + 0] * B[0 * 4 + c] + A[r * 4 + 1] * B[1 * 4 + c] + A[r * 4 + 2] * B[2 * 4 + c] + A[r * 4 + 3] * B[3 * 4 + c];
    return O;
}
static std::array<float, 16> inv_row(const std::array<float, 16>& M) {
    XMFLOAT4X4 f; std::memcpy(&f, M.data(), sizeof(f));
    XMVECTOR det; XMMATRIX I = XMMatrixInverse(&det, XMLoadFloat4x4(&f));
    XMFLOAT4X4 out; XMStoreFloat4x4(&out, I);
    std::array<float, 16> R; std::memcpy(R.data(), &out, sizeof(out)); return R;
}

static void scan_animations(std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW(L".\\animations\\*.glb", &fd);
    if (h == INVALID_HANDLE_VALUE) { wprintf(L"[anim] none in .\\animations\\\n"); return; }
    do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        wchar_t full[MAX_PATH]{}; _wfullpath(full, (std::wstring(L".\\animations\\") + fd.cFileName).c_str(), MAX_PATH);
        out.emplace_back(full);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    wprintf(L"[anim] found %zu clip file(s)\n", out.size());
}

struct ExtAnim { rr::GLTFScene sc; std::wstring label; bool ok = false; };

int main(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    ensure_console();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    const int W = 1280, H = 720;
    HWND hwnd = make_hwnd(hi, W, H);
    if (!hwnd) return 1;

    // --- Renderer ---
    rr::Renderer* renderer = nullptr;
    rr::WindowDesc wd{ hwnd, (uint32_t)W, (uint32_t)H, true };
    if (rr::Renderer::Create({ wd }, &renderer) != rr::Result::Ok) {
        MessageBox(hwnd, L"Renderer::Create failed", L"RiftRenderer", MB_ICONERROR);
        return 2;
    }
    rr::Device* dev = renderer->GetDevice();
    rr::CommandList* cl = renderer->GetImmediate();

    // --- Load rig (Superhuman_Man.glb) ---
    rr::GLTFScene rig;
    {
        wchar_t a0[MAX_PATH]{}; _wfullpath(a0, L"Superhuman_Man.glb", MAX_PATH);
        std::string err;
        if (!rr::LoadGLB(a0, rig, &err)) {
            MessageBox(hwnd, L"Superhuman_Man.glb not found/failed.", L"RiftRenderer", MB_ICONERROR);
            return 3;
        }
    }
    const uint32_t jointCount = (uint32_t)rig.skin.joints.size();
    const uint32_t indexCount = (uint32_t)rig.mesh.indices.size();
    printf("[rig] joints=%u  verts=%zu  idx=%u  stride=%u\n",
        jointCount, rig.mesh.vertices.size() / rig.mesh.stride, indexCount, rig.mesh.stride);

    // --- Optional clip bank ---
    std::vector<std::wstring> animFiles; scan_animations(animFiles);
    std::vector<ExtAnim> clips;
    for (auto& p : animFiles) {
        ExtAnim e; e.label = p.substr(p.find_last_of(L"/\\") + 1);
        std::string err;
        if (rr::LoadGLB(p, e.sc, &err) && e.sc.anim.duration > 0 && !e.sc.skin.joints.empty()) {
            e.ok = true; clips.push_back(std::move(e));
        }
    }
    // Fallback to rig's own animation (if present)
    bool haveRigAnim = rig.anim.duration > 0.f;

    // --- Pack VB to 64B layout: P3 N3 UV2 J16x4 pad8 W4 ---
    struct PackedV { XMFLOAT3 p; XMFLOAT3 n; XMFLOAT2 uv; uint16_t j[4]; uint16_t _pad[4]; XMFLOAT4 w; };
    static_assert(sizeof(PackedV) == 64, "PackedV must be 64 bytes");
    const uint8_t* src = rig.mesh.vertices.data();
    const uint32_t stride = rig.mesh.stride;
    const size_t vcount = stride ? (rig.mesh.vertices.size() / stride) : 0;
    std::vector<PackedV> packed(vcount);
    for (size_t i = 0; i < vcount; ++i) {
        const uint8_t* s = src + i * stride;
        std::memcpy(&packed[i].p, s + 0, 12);
        std::memcpy(&packed[i].n, s + 12, 12);
        std::memcpy(&packed[i].uv, s + 24, 8);
        packed[i].j[0] = *(const uint16_t*)(s + 32);
        packed[i].j[1] = *(const uint16_t*)(s + 34);
        packed[i].j[2] = *(const uint16_t*)(s + 36);
        packed[i].j[3] = *(const uint16_t*)(s + 38);
        packed[i]._pad[0] = packed[i]._pad[1] = packed[i]._pad[2] = packed[i]._pad[3] = 0;
        packed[i].w.x = *(const float*)(s + 48);
        packed[i].w.y = *(const float*)(s + 52);
        packed[i].w.z = *(const float*)(s + 56);
        packed[i].w.w = *(const float*)(s + 60);
        // normalize
 // normalize weights
        float sum = packed[i].w.x + packed[i].w.y + packed[i].w.z + packed[i].w.w;
        if (sum > 1e-6f) {
            packed[i].w.x /= sum;
            packed[i].w.y /= sum;
            packed[i].w.z /= sum;
            packed[i].w.w /= sum;
        }
        // clamp negatives to zero (defensive)
        packed[i].w.x = (packed[i].w.x < 0.0f) ? 0.0f : packed[i].w.x;
        packed[i].w.y = (packed[i].w.y < 0.0f) ? 0.0f : packed[i].w.y;
        packed[i].w.z = (packed[i].w.z < 0.0f) ? 0.0f : packed[i].w.z;
        packed[i].w.w = (packed[i].w.w < 0.0f) ? 0.0f : packed[i].w.w;

    }

    rr::Buffer* VB = nullptr, * IB = nullptr;
    rr::BufferDesc vbd{ rr::BufferKind::Vertex, rr::Usage::Default, (uint32_t)(packed.size() * sizeof(PackedV)), (uint32_t)sizeof(PackedV) };
    rr::CreateBuffer(dev, vbd, &VB); VB->Update(packed.data(), (uint32_t)(packed.size() * sizeof(PackedV)));
    rr::BufferDesc ibd{ rr::BufferKind::Index, rr::Usage::Default, indexCount * 4u, 4u };
    rr::CreateBuffer(dev, ibd, &IB); IB->Update(rig.mesh.indices.data(), indexCount * 4u);

    // --- Load shaders (.cso) ---
    rr::Shader* VS = nullptr, * PS = nullptr;
    auto vsb = load_file(L".\\shaders\\vs_skinned.cso");
    auto psb = load_file(L".\\shaders\\ps_skinned.cso");
    if (vsb.empty() || psb.empty()) {
        MessageBox(hwnd, L"Missing shaders\\vs_skinned.cso or ps_skinned.cso", L"RiftRenderer", MB_ICONERROR);
        return 4;
    }
    rr::CreateShader(dev, { vsb.data(), vsb.size(), rr::ShaderStage::VS }, &VS);
    rr::CreateShader(dev, { psb.data(), psb.size(), rr::ShaderStage::PS }, &PS);

    // --- Pipeline (VS reflection for IL) ---
    rr::Pipeline* pipe = nullptr;
    rr::PipelineDesc pd{}; pd.vs = VS; pd.ps = PS; pd.input = nullptr; pd.topology = rr::Topology::Triangles;
    rr::CreatePipeline(dev, pd, &pipe);

    // --- Constant buffers (b0,b1,b2,b3) ---
    rr::Buffer* CBFrame = nullptr, * CBObject = nullptr, * CBBones = nullptr, * CBMaterial = nullptr;
    rr::CreateBuffer(dev, { rr::BufferKind::Constant, rr::Usage::Dynamic, 80, 0 }, &CBFrame); // 4x4 + light
    rr::CreateBuffer(dev, { rr::BufferKind::Constant, rr::Usage::Dynamic, 64, 0 }, &CBObject);
    rr::CreateBuffer(dev, { rr::BufferKind::Constant, rr::Usage::Dynamic, std::max(1u,jointCount) * 64u, 0 }, &CBBones);
    rr::CreateBuffer(dev, { rr::BufferKind::Constant, rr::Usage::Dynamic, 32, 0 }, &CBMaterial);

    // --- Texture/sampler (optional) ---
    rr::Texture2D* Albedo = nullptr; rr::Sampler* Samp = nullptr;
    { wchar_t p0[MAX_PATH]{}; _wfullpath(p0, L"albedo.png", MAX_PATH); rr::WIC_Load_RGBA8(dev, p0, &Albedo, &Samp); }

    // --- Camera (fit to mesh bounds) ---
    auto compute_bounds = [&]() {
        float mn[3] = { FLT_MAX,FLT_MAX,FLT_MAX }, mx[3] = { -FLT_MAX,-FLT_MAX,-FLT_MAX };
        const uint8_t* b = rig.mesh.vertices.data(); const uint32_t st = rig.mesh.stride; const size_t n = st ? rig.mesh.vertices.size() / st : 0;
        for (size_t i = 0; i < n; ++i) {
            const float* p = reinterpret_cast<const float*>(b + i * st);
            mn[0] = std::min(mn[0], p[0]); mn[1] = std::min(mn[1], p[1]); mn[2] = std::min(mn[2], p[2]);
            mx[0] = std::max(mx[0], p[0]); mx[1] = std::max(mx[1], p[1]); mx[2] = std::max(mx[2], p[2]);
        }
        XMFLOAT3 c{ (mn[0] + mx[0]) * 0.5f,(mn[1] + mx[1]) * 0.5f,(mn[2] + mx[2]) * 0.5f };
        float rx = mx[0] - mn[0], ry = mx[1] - mn[1], rz = mx[2] - mn[2];
        float r = 0.5f * std::sqrt(rx * rx + ry * ry + rz * rz);
        return std::pair<XMFLOAT3, float>(c, r);
        };
    auto [C, R] = compute_bounds();
    auto make_frameCB = [&](float aspect) {
        struct { XMFLOAT4X4 VP; XMFLOAT4 light; } cb{};
        float fov = XM_PIDIV4, nz = 0.05f, fz = 500.f;
        float dist = (R <= 1e-4f) ? 3.f : (R / std::tan(fov * 0.5f)) * 1.5f;
        XMVECTOR eye = XMVectorSet(C.x, C.y + R * 0.15f, C.z - dist, 1);
        XMVECTOR at = XMVectorSet(C.x, C.y + R * 0.10f, C.z, 1);
        XMMATRIX V = XMMatrixLookAtLH(eye, at, XMVectorSet(0, 1, 0, 0));
        XMMATRIX P = XMMatrixPerspectiveFovLH(fov, aspect, nz, fz);
        XMMATRIX VP = XMMatrixTranspose(V * P);
        XMStoreFloat4x4(&cb.VP, VP);
        cb.light = XMFLOAT4(0.3f, 0.7f, 0.6f, 0.f);
        return cb;
        };
    auto fcb = make_frameCB((float)W / H); CBFrame->Update(&fcb, sizeof(fcb));

    // u_Model = identity (transpose for HLSL column-major)
    XMFLOAT4X4 modelT; XMStoreFloat4x4(&modelT, XMMatrixTranspose(XMMatrixIdentity()));
    CBObject->Update(&modelT, sizeof(modelT));

    // material
    struct MatCB { float baseColor[4]; float unlit; float _pad[3]; } mat{};
    mat.baseColor[0] = mat.baseColor[1] = mat.baseColor[2] = mat.baseColor[3] = 1.0f; mat.unlit = 0.0f;
    CBMaterial->Update(&mat, sizeof(mat));

    // pose holders
    rr::Pose pose; rr::BuildBindPose(rig, pose); rr::ComputeGlobals(rig.skin, pose);

    // playback
    float t = 0.f, speed = 1.f; bool playing = true;
    auto edge = [](SHORT s, bool& prev) { bool now = (s & 0x8000) != 0; bool e = now && !prev; prev = now; return e; };
    bool pSp = false, pL = false, pR = false, pPlus = false, pMinus = false;
    bool numPrev[10]{}; int activeClip = -1;

    rr::Viewport vp{ 0,0,(float)W,(float)H,0.0f,1.0f };
    bool running = true; int frame = 0;

    while (running) {
        pump(running);

        // input
        if (edge(GetAsyncKeyState(VK_SPACE), pSp)) playing = !playing;
        if (edge(GetAsyncKeyState(VK_OEM_PLUS), pPlus)) speed = std::min(4.0f, speed * 1.25f);
        if (edge(GetAsyncKeyState(VK_OEM_MINUS), pMinus)) speed = std::max(0.25f, speed / 1.25f);
        if (edge(GetAsyncKeyState(VK_LEFT), pL))  t = std::max(0.f, t - 0.1f);
        if (edge(GetAsyncKeyState(VK_RIGHT), pR)) t += 0.1f;

        for (int i = 0; i < 9; ++i) {
            bool now = (GetAsyncKeyState('1' + i) & 0x8000) != 0;
            if (now && !numPrev[i] && i < (int)clips.size()) { activeClip = i; t = 0.f; wprintf(L"[anim] -> %ls\n", clips[i].label.c_str()); }
            numPrev[i] = now;
        }

        // sample anim (clip if selected, else rig's own anim if any)
        if (playing) {
            float dur = 0.f;
            if (activeClip >= 0 && activeClip < (int)clips.size()) dur = clips[activeClip].sc.anim.duration;
            else if (haveRigAnim) dur = rig.anim.duration;
            if (dur > 0.f) { t += (1.f / 60.f) * speed; if (t > dur) t = 0.f; }
        }

        if (activeClip >= 0 && activeClip < (int)clips.size()) {
            rr::BuildBindPose(rig, pose); // start from bind (locals)
            rr::Pose src; rr::BuildBindPose(clips[activeClip].sc, src);
            rr::SampleAnim(clips[activeClip].sc, t, src);
            rr::ComputeGlobals(clips[activeClip].sc.skin, src);

            // naive: if topologies match 1:1 (same joint order), copy locals by joint index
            // (Your rig/clip set already matches; if not, add your mapping function.)
            for (size_t j = 0; j < rig.skin.joints.size() && j < src.global.size(); ++j) {
                int dn = rig.skin.joints[j];
                int sn = clips[activeClip].sc.skin.joints[j];
                if ((size_t)dn < pose.local.size() && (size_t)sn < src.local.size()) {
                    // Δlocal = inv(L0_s)*L_s(t); L_d(t) = L0_d * Δlocal
                    rr::Pose bindS, bindD; rr::BuildBindPose(clips[activeClip].sc, bindS); rr::BuildBindPose(rig, bindD);
                    auto Delta = mul_row(inv_row(bindS.local[(size_t)sn]), src.local[(size_t)sn]);
                    pose.local[(size_t)dn] = mul_row(bindD.local[(size_t)dn], Delta);
                }
            }
            rr::ComputeGlobals(rig.skin, pose);
        }
        else if (haveRigAnim) {
            rr::SampleAnim(rig, t, pose);
            rr::ComputeGlobals(rig.skin, pose);
        }
        else {
            rr::BuildBindPose(rig, pose);
            rr::ComputeGlobals(rig.skin, pose);
        }

        // Build palette S = inv(G_mesh) * G_joint * InvBind  (row-major), then transpose for GPU (column-major)
        std::vector<std::array<float, 16>> palGPU;
        {
            const std::array<float, 16> I4{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
            // mesh node guess = parent of skeleton root (if exists)
            int rootNode = rig.skin.joints.empty() ? -1 : rig.skin.joints[0];
            int meshNode = (rootNode >= 0 && (size_t)rootNode < rig.skin.nodeParent.size()) ? rig.skin.nodeParent[(size_t)rootNode] : rootNode;
            const auto& Gm = (meshNode >= 0 && (size_t)meshNode < pose.global.size()) ? pose.global[(size_t)meshNode] : I4;
            auto invGm = inv_row(Gm);

            palGPU.resize(rig.skin.joints.size());
            for (size_t j = 0; j < rig.skin.joints.size(); ++j) {
                int node = rig.skin.joints[j];
                const auto& Gt = pose.global[(size_t)node];
                const auto& InvB = rig.skin.invBind[j];
                auto S = mul_row(invGm, mul_row(Gt, InvB)); // row-major
                transpose_in_place(S);                       // upload as column-major
                palGPU[j] = S;
            }
        }
        if (!palGPU.empty()) CBBones->Update(palGPU.data(), (uint32_t)palGPU.size() * 64u);

        // refresh frame CB (in case window changes later)
        auto fcb2 = make_frameCB((float)W / H);
        CBFrame->Update(&fcb2, sizeof(fcb2));

        // draw
        dev->BeginFrame(0.07f, 0.07f, 0.09f, 1.0f);
        cl->Begin();
        cl->SetPipeline(pipe);
        cl->SetViewport(vp);
        cl->BindVertexBuffer(VB, 0, 0);
        cl->BindIndexBuffer(IB, rr::Format::R32_UINT);
        cl->VS_Const(0, CBFrame);
        cl->VS_Const(1, CBObject);
        cl->VS_Const(2, CBBones);
        cl->PS_Const(3, CBMaterial);
        if (Albedo) cl->PS_SRV(0, Albedo);
        if (Samp)   cl->PS_Sampler(0, Samp);
        cl->DrawIndexed(indexCount, 0, 0);
        cl->End();
        dev->EndFrame();

        ++frame;
        Sleep(1);
    }

    // cleanup
    if (Samp) Samp->Destroy();
    if (Albedo) Albedo->Destroy();
    if (CBMaterial) CBMaterial->Destroy();
    if (CBBones) CBBones->Destroy();
    if (CBObject) CBObject->Destroy();
    if (CBFrame) CBFrame->Destroy();
    if (IB) IB->Destroy();
    if (VB) VB->Destroy();
    if (pipe) pipe->Destroy();
    if (VS) VS->Destroy();
    if (PS) PS->Destroy();
    if (renderer) renderer->Destroy();
    DestroyWindow(hwnd);
    CoUninitialize();
    return 0;
}
