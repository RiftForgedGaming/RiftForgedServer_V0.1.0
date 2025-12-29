// RiftRenderBench_dx11.cpp — RR + OZZ + WorldPass (Skybox/Terrain) (DX11, Column-Major)
// Hotkeys: Space play/pause, +/- speed
//          H free/orbit, K anchor (bounds only for now), R reset look, F FOV, Esc quit

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#ifdef max
#undef max
#endif
#ifdef min
#undef min
#endif
#include <shellapi.h>
#include <objbase.h>
#include <wincodec.h>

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
#include <filesystem>
#include <unordered_map>
#include <memory>
#include <chrono>
#include <iostream>

#include "include/RMath.hpp"
#include "include/RiftAnimations/RiftAnimations.hpp"
#include "include/RiftRenderer/rr_types.hpp"
#include "include/RiftRenderer/rr_gltf.hpp"
#include "include/RiftRenderer/rr_dx11.hpp"
#include "include/RiftRenderer/rr_world.hpp"

using namespace RMath;
namespace fs = std::filesystem;

// ---------- globals / input ----------

struct Cam {
    RVec3 pos{ 0, 1.6f, 6.0f };
    RVec3 at{ 0.0f, 1.4f, 0.0f };
    RVec3 target{ 0, 1.0f, 0 };
    RVec3 anchorCached{ 0, 1, 0 };

    int   anchorMode = 0;

    float yaw = 3.14159265359f;
    float pitch = -0.10f;
    float roll = 0.f;
    float fovDeg = 65.f;
    float moveSpeed = 4.f;

    float orbitAz = 0.f;
    float orbitEl = -0.10f;
    float orbitDist = 6.f;

    bool  free = false;
    bool  mouseLook = false;
    bool  altOrbit = false;
    bool  mmbPan = false;
    POINT lastMouse{ 0,0 };
};
static Cam g_cam;

static unsigned char g_key[256]{};
static inline bool kd(int vk) { return g_key[vk] != 0; }

static int g_winW = 1280;
static int g_winH = 720;

// renderer/world handles for WM_SIZE
static rr::RendererDX11* g_renderer = nullptr;
static rr::WorldPassDX11* g_world = nullptr;

// ---- Model assets (added block) ----
static rr::RendererDX11* g_rrPtr = nullptr;
static bool              g_modelReady = false;
static rr::TexSet        g_modelTex{};
static rr::MaterialCPU   g_modelMat{};
static RVec3             g_modelBoundsC{ 0, 1, 0 };
static float             g_modelBoundsR = 2.0f;

// ---------- FP determinism ----------

#include <xmmintrin.h>
#include <pmmintrin.h>
#include <cfenv>

static void InitDeterministicFP() {
    std::fesetround(FE_TONEAREST);
    std::feclearexcept(FE_ALL_EXCEPT);
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    unsigned mx = _mm_getcsr();
    mx |= (1u << 15) | (1u << 6);
    _mm_setcsr(mx);
}

// ---------- helpers ----------

static std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n == MAX_PATH) return L".";
    std::wstring p(buf, buf + n);
    size_t slash = p.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : p.substr(0, slash);
}

static void ensure_console() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
}

static inline float Deg2Rad(float d) { return d * 3.14159265358979323846f / 180.0f; }

static std::pair<RVec3, float> compute_bounds(const rr::GLTFScene& rig) {
    const uint32_t stride = rig.mesh.stride;
    if (stride < 12 || rig.mesh.vertices.empty()) {
        return { RVec3{0,1,0}, 2.0f };
    }

    float mn[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
    float mx[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
    const uint8_t* base = rig.mesh.vertices.data();
    size_t vcount = rig.mesh.vertices.size() / stride;

    for (size_t i = 0; i < vcount; ++i) {
        const float* p = reinterpret_cast<const float*>(base + i * stride);
        mn[0] = std::min(mn[0], p[0]);
        mn[1] = std::min(mn[1], p[1]);
        mn[2] = std::min(mn[2], p[2]);
        mx[0] = std::max(mx[0], p[0]);
        mx[1] = std::max(mx[1], p[1]);
        mx[2] = std::max(mx[2], p[2]);
    }

    RVec3 c{
        (mn[0] + mx[0]) * 0.5f,
        (mn[1] + mx[1]) * 0.5f,
        (mn[2] + mx[2]) * 0.5f
    };

    float rx = mx[0] - mn[0];
    float ry = mx[1] - mn[1];
    float rz = mx[2] - mn[2];
    float r = 0.5f * std::sqrt(rx * rx + ry * ry + rz * rz);
    if (!(r > 0.0f)) r = 2.0f;

    return { c, r };
}

static float FitOrbitDistForSphere(float radius, float fovY_deg, float aspect, float margin = 1.15f) {
    float fovy = Deg2Rad(fovY_deg);
    float fovx = 2.0f * std::atan(std::tan(fovy * 0.5f) * aspect);
    float needY = radius / std::tan(fovy * 0.5f);
    float needX = radius / std::tan(fovx * 0.5f);
    return margin * std::max(needX, needY);
}

static const std::array<float, 16> kI4{
    1,0,0,0,
    0,1,0,0,
    0,0,1,0,
    0,0,0,1
};

// ---- Added helper block (standalone, not used by existing flow) ----
static std::pair<RVec3, float> ComputeGLTFBounds(const rr::GLTFScene& rig) {
    return compute_bounds(rig);
}

static void InitModelAssets_Bench(rr::RendererDX11& renderer,
    const rr::MaterialCPU& mat,
    const rr::TexSet& tex,
    const RVec3& C, float R) {
    g_rrPtr = &renderer;
    g_modelMat = mat;
    g_modelTex = tex;
    g_modelBoundsC = C;
    g_modelBoundsR = R;
    g_modelReady = true;
}

static void PerFrameModelDraw_Bench(rr::RendererDX11& r,
    const std::array<float, 16>& VPcm,
    const std::array<float, 16>& worldCM,
    bool identityGm) {
    if (!g_modelReady) return;
    r.setViewProjCM(VPcm.data());
    // r.tickAnimation(1.0f/60.0f); // the main loop already advances animation
    r.drawSkinnedAtWorld(worldCM, g_modelMat, g_modelTex, identityGm);
}

// ---------- camera ----------

static RMat4 BuildViewFromCamera(const Cam& cam) {
    const float cy = std::cos(cam.yaw), sy = std::sin(cam.yaw);
    const float cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);

    const RVec3 eye{ cam.pos.x, cam.pos.y, cam.pos.z };
    const RVec3 fwd{ sy * cp, sp, -cy * cp };
    const RVec3 at{ eye.x + fwd.x, eye.y + fwd.y, eye.z + fwd.z };

    RVec3 up{ 0, 1, 0 };
    const float dotUp = up.x * fwd.x + up.y * fwd.y + up.z * fwd.z;
    if (std::fabs(dotUp) > 0.98f) {
        RVec3 right = Normalize(RVec3{ fwd.z, 0.f, -fwd.x });
        if (Length(right) < 1e-6f) right = RVec3{ 1,0,0 };
        up = Normalize(RVec3{
            right.y * fwd.z - right.z * fwd.y,
            right.z * fwd.x - right.x * fwd.z,
            right.x * fwd.y - right.y * fwd.x
            });
    }

    return RMat4::LookAtLH(eye, at, up);
}

static void UpdateCamera(float dt, const RVec3& boundsCenter) {
    RVec3 anchor = boundsCenter;
    g_cam.anchorCached = anchor;
    g_cam.target = anchor;

    if (g_cam.free && !g_cam.altOrbit) {
        float speed = g_cam.moveSpeed *
            (kd(VK_SHIFT) ? 2.f : 1.f) *
            (kd(VK_CONTROL) ? 0.5f : 1.f);

        const float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
        const float cp = std::cos(g_cam.pitch), sp = std::sin(g_cam.pitch);
        RVec3 fwd{ sy * cp, sp, -cy * cp };
        RVec3 right{ cy, 0.f, sy };

        if (kd('W') || kd(VK_UP))    g_cam.pos = g_cam.pos + fwd * (speed * dt);
        if (kd('S') || kd(VK_DOWN))  g_cam.pos = g_cam.pos - fwd * (speed * dt);
        if (kd('D') || kd(VK_RIGHT)) g_cam.pos = g_cam.pos + right * (speed * dt);
        if (kd('A') || kd(VK_LEFT))  g_cam.pos = g_cam.pos - right * (speed * dt);
        if (kd('E') || kd(VK_PRIOR)) g_cam.pos.y += speed * dt;
        if (kd('Q') || kd(VK_NEXT))  g_cam.pos.y -= speed * dt;

        g_cam.at = { g_cam.pos.x + fwd.x,
                     g_cam.pos.y + fwd.y,
                     g_cam.pos.z + fwd.z };
    }
    else {
        float ca = std::cos(g_cam.orbitAz), sa = std::sin(g_cam.orbitAz);
        float ce = std::cos(g_cam.orbitEl), se = std::sin(g_cam.orbitEl);
        RVec3 offset{
            +sa * ce * g_cam.orbitDist,
             se * g_cam.orbitDist,
            -ca * ce * g_cam.orbitDist
        };
        g_cam.pos = { g_cam.target.x - offset.x,
                      g_cam.target.y - offset.y,
                      g_cam.target.z - offset.z };
        g_cam.at = g_cam.target;
    }
}

// ---------- WinMain / WndProc ----------

int main(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    ensure_console();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    InitDeterministicFP();

    const int W0 = 1280, H0 = 720;

    WNDCLASS wc{};
    wc.hInstance = hi;
    wc.lpszClassName = L"RiftBenchWndDX11";
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l)->LRESULT {
        switch (m) {
        case WM_ACTIVATE:
            if (LOWORD(w) != WA_INACTIVE) {
                SetActiveWindow(h);
                SetFocus(h);
            }
            return 0;

        case WM_CLOSE:
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_RBUTTONDOWN:
            SetForegroundWindow(h);
            SetActiveWindow(h);
            SetFocus(h);
            g_cam.mouseLook = true;
            ShowCursor(FALSE);
            SetCapture(h);
            g_cam.lastMouse.x = LOWORD(l);
            g_cam.lastMouse.y = HIWORD(l);
            return 0;

        case WM_RBUTTONUP:
            g_cam.mouseLook = false;
            ReleaseCapture();
            ShowCursor(TRUE);
            return 0;

        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(w);
            float steps = float(delta) / 120.0f;
            if (g_cam.free) {
                const float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
                const float cp = std::cos(g_cam.pitch), sp = std::sin(g_cam.pitch);
                RVec3 fwd{ sy * cp, sp, -cy * cp };
                float k = g_cam.moveSpeed * 0.5f * steps;
                g_cam.pos = {
                    g_cam.pos.x + fwd.x * k,
                    g_cam.pos.y + fwd.y * k,
                    g_cam.pos.z + fwd.z * k
                };
            }
            else {
                g_cam.orbitDist = std::max(0.05f, g_cam.orbitDist * std::pow(0.9f, steps));
            }
            return 0;
        }

        case WM_MBUTTONDOWN:
            g_cam.mmbPan = true;
            SetCapture(h);
            g_cam.lastMouse = { (short)LOWORD(l), (short)HIWORD(l) };
            return 0;

        case WM_MBUTTONUP:
            g_cam.mmbPan = false;
            ReleaseCapture();
            return 0;

        case WM_MOUSEMOVE: {
            POINT p{ (short)LOWORD(l), (short)HIWORD(l) };
            float dxm = float(p.x - g_cam.lastMouse.x);
            float dym = float(p.y - g_cam.lastMouse.y);
            g_cam.lastMouse = p;

            const bool orbiting = (!g_cam.free) || g_cam.altOrbit;
            const float sensX = 0.0025f, sensY = 0.0020f, panSens = 0.0020f;

            if (g_cam.mouseLook) {
                if (orbiting) {
                    g_cam.orbitAz += dxm * sensX;
                    g_cam.orbitEl = std::clamp(g_cam.orbitEl - dym * sensY, -1.553f, +1.553f);
                }
                else {
                    g_cam.yaw += dxm * sensX;
                    g_cam.pitch = std::clamp(g_cam.pitch - dym * sensY, -1.553f, +1.553f);
                }
            }
            else if (g_cam.mmbPan) {
                const float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
                RVec3 right{ cy, 0.f, sy };
                RVec3 up{ 0.f, 1.f, 0.f };
                float scale = panSens * (g_cam.free ? 1.0f : g_cam.orbitDist);
                RVec3 delta{
                    -(right.x * dxm + up.x * dym) * scale,
                    -(right.y * dxm + up.y * dym) * scale,
                    -(right.z * dxm + up.z * dym) * scale
                };
                if (g_cam.free) {
                    g_cam.pos = { g_cam.pos.x + delta.x, g_cam.pos.y + delta.y, g_cam.pos.z + delta.z };
                }
                else {
                    g_cam.target = { g_cam.target.x + delta.x, g_cam.target.y + delta.y, g_cam.target.z + delta.z };
                }
            }
            return 0;
        }

        case WM_KEYDOWN: {
            const UINT vk = (UINT)w & 0xFF;
            g_key[vk] = 1;

            const bool first = ((l & 0x40000000) == 0);
            if (vk == VK_MENU) g_cam.altOrbit = true;

            switch (vk) {
            case VK_ESCAPE:
                if (first) DestroyWindow(h);
                break;
            case 'H':
                if (first) g_cam.free = !g_cam.free;
                break;
            case 'K':
                if (first) g_cam.anchorMode = (g_cam.anchorMode + 1) % 1;
                break;
            case 'R':
                if (first) {
                    g_cam.yaw = 3.14159265359f;
                    g_cam.pitch = -0.10f;
                }
                break;
            case 'F':
                if (first) {
                    bool dec = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    g_cam.fovDeg = std::clamp(g_cam.fovDeg + (dec ? -5.f : 5.f), 30.f, 100.f);
                }
                break;
            }
        } return 0;

        case WM_KEYUP:
            g_key[(UINT)w & 0xFF] = 0;
            if (((UINT)w & 0xFF) == VK_MENU) g_cam.altOrbit = false;
            return 0;

        case WM_SIZE: {
            g_winW = LOWORD(l);
            g_winH = HIWORD(l);

            const int wpx = std::max(1, g_winW);
            const int hpx = std::max(1, g_winH);

            if (g_renderer) g_renderer->resize(wpx, hpx);
            if (g_world)    g_world->resize(wpx, hpx);
            return 0;
        }
        }

        return DefWindowProc(h, m, w, l);
        };

    RegisterClass(&wc);

    DWORD ws = WS_OVERLAPPEDWINDOW;
    RECT r{ 0,0,W0,H0 };
    AdjustWindowRect(&r, ws, FALSE);

    HWND hwnd = CreateWindow(
        wc.lpszClassName,
        L"RiftRenderer — OZZ Skinned + World (DX11, CM)",
        ws | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, hi, nullptr
    );
    if (!hwnd) return 1;

    // ---------- Renderer init ----------

    rr::RendererDX11 renderer;
    g_renderer = &renderer;

    rr::InitDX11 initDX{};
    initDX.hwnd = hwnd;
    initDX.width = W0;
    initDX.height = H0;

    if (!renderer.init(initDX)) {
        MessageBox(hwnd, L"RendererDX11 init failed", L"DX11", MB_ICONERROR);
        g_renderer = nullptr;
        return 2;
    }

    rr::WorldPassDX11 world;
    g_world = &world;

    rr::DxHandles dx{};
    if (!renderer.getDxHandles(dx) || !dx.dev || !dx.ctx) {
        MessageBox(hwnd, L"renderer.getDxHandles failed", L"DX11", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 2;
    }

    if (!world.init(dx.dev, dx.ctx)) {
        MessageBox(hwnd, L"WorldPassDX11 init failed", L"DX11", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 2;
    }
    world.resize(W0, H0);

    std::wstring exeRoot = GetExeDirW();
    const std::wstring relSkeleton = L"Animations\\AnimationLibrary_Godot_Standard\\skeleton.ozz";
    const std::wstring absSkeleton = exeRoot + L"\\" + relSkeleton;
    const std::wstring meshW = exeRoot + L"\\Superhuman_Man.glb";

    wprintf(L"[paths] root=%ls\n", exeRoot.c_str());
    wprintf(L"[paths] mesh=%ls\n", meshW.c_str());
    wprintf(L"[paths] skeleton=%ls\n", absSkeleton.c_str());

    fs::path meshPath(meshW);
    if (!renderer.loadGLB(meshPath)) {
        MessageBox(hwnd, L"renderer.loadGLB failed", L"RiftRenderer", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 3;
    }

    rr::GLTFScene rig{};
    {
        std::string err;
        if (!fs::exists(meshPath) || !rr::LoadGLB(meshW.c_str(), rig, &err)) {
            wchar_t msg[768];
            swprintf(msg, 768, L"GLB load failed:\n%ls\nerr='%hs'", meshW.c_str(), err.c_str());
            MessageBox(hwnd, msg, L"RiftRenderer", MB_ICONERROR);
            g_world = nullptr;
            g_renderer = nullptr;
            return 4;
        }
    }

    if (!fs::exists(absSkeleton)) {
        wchar_t msg[768];
        swprintf(msg, 768, L"Missing skeleton:\n%ls", absSkeleton.c_str());
        MessageBox(hwnd, msg, L"OZZ", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 5;
    }

    std::vector<std::pair<std::string, std::string>> nameToFile;
    {
        const std::wstring relPrefix = L"Animations\\AnimationLibrary_Godot_Standard\\clips";
        const std::wstring absDir = exeRoot + L"\\" + relPrefix;

        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((absDir + L"\\*.ozz").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::wstring fname(fd.cFileName);
                std::wstring stem = fname;
                size_t dot = stem.find_last_of(L'.');
                if (dot != std::wstring::npos) stem.resize(dot);

                std::wstring relW = relPrefix + L"\\" + fname;
                nameToFile.emplace_back(
                    std::string(stem.begin(), stem.end()),
                    std::string(relW.begin(), relW.end())
                );
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    if (nameToFile.empty()) {
        MessageBox(hwnd, L"No .ozz clips found under Animations/.../clips", L"OZZ", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 6;
    }

    std::string root8(exeRoot.begin(), exeRoot.end());
    if (!renderer.loadOzzRig(root8, nameToFile)) {
        MessageBox(hwnd, L"renderer.loadOzzRig failed", L"OZZ", MB_ICONERROR);
        g_world = nullptr;
        g_renderer = nullptr;
        return 7;
    }

    std::unordered_map<std::string, rr::MaterialCPU> matLib;
    renderer.loadMaterialsV1(exeRoot + L"\\data\\materials\\materials_v1.json", matLib);

    rr::MaterialCPU activeMat{};
    if (auto it = matLib.find("ELM_CLAY"); it != matLib.end())
        activeMat = it->second;

    rr::TexSet texSet = renderer.loadSuperhumanTextures(exeRoot);
    wprintf(L"[tex] base=%p  norm=%p  rma=%p\n", texSet.base, texSet.norm, texSet.rma);

    auto [C, R] = compute_bounds(rig);

    // Added: seed the model asset block from bench loads
    InitModelAssets_Bench(renderer, activeMat, texSet, C, R);

    g_cam.anchorCached = C;
    g_cam.free = false;
    g_cam.yaw = 3.14159265359f;
    g_cam.pitch = -0.10f;

    float aspect0 = float(std::max(1, W0)) / float(std::max(1, H0));
    g_cam.orbitDist = FitOrbitDistForSphere(R, g_cam.fovDeg, aspect0, 1.15f);
    g_cam.pos = { C.x, C.y, C.z + g_cam.orbitDist };
    g_cam.at = C;
    g_cam.target = C;

    float speed = 1.0f;
    bool  playing = true;
    bool  identityGm = false;

    auto edge = [](SHORT s, bool& prev) {
        bool now = (s & 0x8000) != 0;
        bool e = now && !prev;
        prev = now;
        return e;
        };

    bool pSp = false, pPlus = false, pMinus = false;

    bool running = true;
    auto tPrev = std::chrono::high_resolution_clock::now();

    while (running) {
        MSG msg{};
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!running) break;

        if (edge(GetAsyncKeyState(VK_SPACE), pSp)) {
            playing = !playing;
            wprintf(L"[diag] play=%d\n", int(playing));
        }
        if (edge(GetAsyncKeyState(VK_OEM_PLUS), pPlus)) {
            speed = std::min(4.f, speed * 1.25f);
            wprintf(L"[diag] +, speed=%.2f\n", speed);
        }
        if (edge(GetAsyncKeyState(VK_OEM_MINUS), pMinus)) {
            speed = std::max(0.25f, speed / 1.25f);
            wprintf(L"[diag] -, speed=%.2f\n", speed);
        }

        auto tNow = std::chrono::high_resolution_clock::now();
        float dtMove = std::chrono::duration<float>(tNow - tPrev).count();
        tPrev = tNow;

        if (playing) {
            renderer.tickAnimation((1.0f / 60.0f) * speed);
        }

        UpdateCamera(dtMove, C);

        float aspect = float(std::max(1, g_winW)) / float(std::max(1, g_winH));
        const float nearZ = std::max(0.10f, 0.03f * g_cam.orbitDist);
        const float farZ = nearZ + (g_cam.orbitDist + 6.0f * R) * 4.0f;

        RMat4 V = BuildViewFromCamera(g_cam);
        RMat4 P = RMat4::PerspectiveFovLH_ZO(Deg2Rad(g_cam.fovDeg), aspect, nearZ, farZ);

        RMat4 VPm = P * V;
        std::array<float, 16> VP{};
        std::memcpy(VP.data(), VPm.data(), 16 * sizeof(float));

        renderer.setViewProjCM(VP.data());
        world.setViewProjCM(VP);
        world.setCameraPos(std::array<float, 3>{ g_cam.pos.x, g_cam.pos.y, g_cam.pos.z });

        float clear[4] = {
            0x18 / 255.f,
            0x1A / 255.f,
            0x20 / 255.f,
            1.0f
        };

        renderer.beginFrame(clear);

        // HARD bind the swapchain targets + viewport before world pass
        dx.ctx->OMSetRenderTargets(1, &dx.rtv, dx.dsv);

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f; vp.TopLeftY = 0.0f;
        vp.Width = (float)g_winW;
        vp.Height = (float)g_winH;
        vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
        dx.ctx->RSSetViewports(1, &vp);

        world.drawSkybox();
        // DEBUG: prove it’s state leakage from WorldPass
        //dx.ctx->ClearState();

        // must rebind backbuffer after ClearState
        dx.ctx->OMSetRenderTargets(1, &dx.rtv, dx.dsv);

        //D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f; vp.TopLeftY = 0.0f;
        vp.Width = (float)g_winW;
        vp.Height = (float)g_winH;
        vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
        dx.ctx->RSSetViewports(1, &vp);

        // re-apply per-frame viewproj to renderer AFTER ClearState (CBs are wiped)
        renderer.setViewProjCM(VP.data());

#if 0
        rr::TerrainDrawDX11 td{};
        td.vb = terrainVB;
        td.ib = terrainIB;
        td.indexCount = terrainIndexCount;
        td.vertexStrideBytes = 24; // float3 pos + float3 normal
        td.indexFormat = rr::IndexFormat::U32;
        td.worldCM = kI4;
        world.drawTerrain(td);
#endif

        std::array<float, 16> worldM = kI4;
        renderer.drawSkinnedAtWorld(worldM, activeMat, texSet, identityGm);

        // Optional added per-frame block (kept separate; not invoked to avoid duplicate draw)
        // PerFrameModelDraw_Bench(renderer, VP, worldM, identityGm);

        renderer.endFrame();

        Sleep(1);
    }

    g_world = nullptr;
    g_renderer = nullptr;
    return 0;
}
