// RiftRenderBench.cpp — Animation State Machine & VFX Test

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
#include <vector>
#include <string>
#include <array>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <iostream>
#include <chrono>

#include "include/RMath.hpp"
#include "include/RiftAnimations/RiftAnimations.hpp"
#include "include/RiftRenderer/rr_types.hpp"
#include "include/RiftRenderer/rr_gltf.hpp"
#include "include/RiftRenderer/rr_dx11.hpp"
#include "include/RiftRenderer/rr_world.hpp"
#include "include/RiftRenderer/rr_vfx.hpp" 

using namespace RMath;
namespace fs = std::filesystem;

// ---------- Globals ----------

struct Cam {
    RVec3 pos{ 0, 1.6f, 3.5f };
    RVec3 target{ 0, 1.0f, 0 };
    float yaw = 3.14159f;
    float pitch = -0.10f;
    float orbitDist = 3.5f;
    bool  mouseLook = false;
    POINT lastMouse{ 0,0 };

    RVec3 at{ 0.0f, 1.4f, 0.0f };
    RVec3 anchorCached{ 0, 1, 0 };
    int   anchorMode = 0;
    float roll = 0.f;
    float fovDeg = 65.f;
    float moveSpeed = 4.f;
    float orbitAz = 0.f;
    float orbitEl = -0.10f;
    bool  free = false;
    bool  altOrbit = false;
    bool  mmbPan = false;
};
static Cam g_cam;

static bool g_keys[256]{};
static int  g_winW = 1280;
static int  g_winH = 720;

// ---------- Helpers ----------

static std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    return p.substr(0, p.find_last_of(L"\\/"));
}

static void EnsureConsole() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    freopen_s((FILE**)stdout, "CONOUT$", "w", stdout);
    freopen_s((FILE**)stderr, "CONOUT$", "w", stderr);
}

static inline float Deg2Rad(float d) {
    return d * 3.14159265358979323846f / 180.0f;
}

static float IntersectFloor(const RVec3& origin, const RVec3& dir) {
    if (dir.y >= -1e-4f) return -1.0f;
    float t = -origin.y / dir.y;
    return (t > 0.0f) ? t : -1.0f;
}

static RMat4 LookAtLH_Local(const RVec3& eye, const RVec3& at, const RVec3& up) {
    RVec3 z = Normalize(at - eye);
    RVec3 x = Normalize(Cross(up, z));
    RVec3 y = Cross(z, x);
    RMat4 M;
    M.m[0] = x.x; M.m[1] = y.x; M.m[2] = z.x; M.m[3] = 0;
    M.m[4] = x.y; M.m[5] = y.y; M.m[6] = z.y; M.m[7] = 0;
    M.m[8] = x.z; M.m[9] = y.z; M.m[10] = z.z; M.m[11] = 0;
    M.m[12] = -Dot(x, eye); M.m[13] = -Dot(y, eye); M.m[14] = -Dot(z, eye); M.m[15] = 1;
    return M;
}

static RMat4 PerspectiveFovLH_ZO_Local(float fovY_rad, float aspect, float zn, float zf) {
    float h = 1.0f / std::tan(fovY_rad * 0.5f);
    float w = h / aspect;
    float q = zf / (zf - zn);
    RMat4 M;
    std::memset(M.m, 0, sizeof(M.m));
    M.m[0] = w;
    M.m[5] = h;
    M.m[10] = q;
    M.m[11] = 1.0f;
    M.m[14] = -zn * q;
    return M;
}

static RMat4 BuildViewFromCamera(const Cam& cam) {
    return LookAtLH_Local(cam.pos, cam.target, { 0,1,0 });
}

static void UpdateCamera(float dt, const RVec3& boundsCenter) {
    if (!g_cam.free) g_cam.target = boundsCenter;
    float sa = std::sin(g_cam.yaw);
    float ca = std::cos(g_cam.yaw);
    float sp = std::sin(g_cam.pitch);
    float cp = std::cos(g_cam.pitch);

    RVec3 offset{
        sa * cp * g_cam.orbitDist,
        -sp * g_cam.orbitDist,
        -ca * cp * g_cam.orbitDist
    };
    g_cam.pos = g_cam.target - offset;
}

// ---------- Main ----------
int main(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    EnsureConsole();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    WNDCLASS wc{};
    wc.hInstance = hi;
    wc.lpszClassName = L"RiftVFXBench";
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
        switch (m) {
        case WM_CLOSE: PostQuitMessage(0); return 0;
        case WM_KEYDOWN: g_keys[w & 0xFF] = true; if (w == VK_ESCAPE) PostQuitMessage(0); return 0;
        case WM_KEYUP:   g_keys[w & 0xFF] = false; return 0;
        case WM_SIZE:    g_winW = LOWORD(l); g_winH = HIWORD(l); return 0;
        case WM_RBUTTONDOWN:
            g_cam.mouseLook = true;
            g_cam.lastMouse = { (short)LOWORD(l), (short)HIWORD(l) };
            ShowCursor(FALSE);
            return 0;
        case WM_RBUTTONUP:
            g_cam.mouseLook = false;
            ShowCursor(TRUE);
            return 0;
        case WM_MOUSEMOVE:
            if (g_cam.mouseLook) {
                short x = LOWORD(l), y = HIWORD(l);
                float dx = (x - g_cam.lastMouse.x) * 0.003f;
                float dy = (y - g_cam.lastMouse.y) * 0.003f;
                g_cam.yaw += dx;
                g_cam.pitch = std::clamp(g_cam.pitch - dy, -1.5f, 1.5f);
                g_cam.lastMouse = { x, y };
            }
            return 0;
        }
        return DefWindowProc(h, m, w, l);
        };
    RegisterClass(&wc);
    HWND hwnd = CreateWindow(wc.lpszClassName, L"RiftRenderer: Animation & VFX", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, g_winW, g_winH, 0, 0, hi, 0);

    rr::RendererDX11 renderer;
    if (!renderer.init({ hwnd, g_winW, g_winH })) return 1;
    renderer.initVFX();

    std::wstring root = GetExeDirW();
    std::wstring meshPath = root + L"\\Superhuman_Man.glb";
    std::wstring animRoot = root + L"\\data\\Animations\\AnimationLibrary_Godot_Standard\\clips";
    std::string clipDirA(animRoot.begin(), animRoot.end());

    if (!renderer.loadGLB(meshPath)) {
        MessageBox(0, L"Mesh not found", L"Error", 0);
        return 1;
    }

    rr::TexSet textures = renderer.loadSuperhumanTextures(root);
    rr::MaterialCPU mat{};

    std::vector<std::pair<std::string, std::string>> clips;
    std::vector<std::string> clipNames;

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW((animRoot + L"\\*.ozz").c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            std::wstring fn = fd.cFileName;
            if (fn == L"skeleton.ozz") continue;
            std::string sfn(fn.begin(), fn.end());
            std::string id = sfn.substr(0, sfn.find_last_of('.'));

            clips.push_back({ id, sfn });
            clipNames.push_back(id); // Required for indexing logic
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    if (!renderer.loadOzzRig(clipDirA, clips)) {
        MessageBox(0, L"Skeleton/Clips load failed", L"Error", 0);
        return 1;
    }

    auto FindClip = [&](const char* substr) -> const ozz::animation::Animation* {
        for (const auto& name : clipNames) {
            if (name.find(substr) != std::string::npos) {
                return renderer.rig().bank.get(name.c_str());
            }
        }
        return nullptr;
        };

    const auto* cIdle = FindClip("Idle_Loop");
    const auto* cCombat = FindClip("Sword_Idle");
    const auto* cAttack = FindClip("Attack");

    int g_currentAnimIdx = 0;
    if (!cIdle && !clipNames.empty()) {
        cIdle = renderer.rig().bank.get(clipNames[0].c_str());
    }

    renderer.player().setLoop(true);
    if (cIdle) renderer.player().bind(&renderer.rig().rig, cIdle);

    RVec3 C = { 0, 1.0f, 0 };
    auto tPrev = std::chrono::high_resolution_clock::now();

    bool wasE = false;
    bool wasComma = false;
    bool wasPeriod = false;

    while (true) {
        MSG msg;
        while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        auto tNow = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(tNow - tPrev).count();
        tPrev = tNow;

        // --- 1. Animation Logic ---
        if (g_keys['1'] && cIdle) {
            renderer.player().bind(&renderer.rig().rig, cIdle);
            renderer.player().setLoop(true);
        }
        if (g_keys['2'] && cCombat) {
            renderer.player().bind(&renderer.rig().rig, cCombat);
            renderer.player().setLoop(true);
        }
        if (g_keys['3'] && cAttack) {
            renderer.player().bind(&renderer.rig().rig, cAttack);
            renderer.player().setLoop(true);
        }

        // Cycle Backward (Comma)
        if (g_keys[VK_OEM_COMMA] && !wasComma && !clipNames.empty()) {
            g_currentAnimIdx = (g_currentAnimIdx - 1 + (int)clipNames.size()) % (int)clipNames.size();
            const auto* clip = renderer.rig().bank.get(clipNames[g_currentAnimIdx].c_str());
            if (clip) {
                renderer.player().bind(&renderer.rig().rig, clip);
                renderer.player().setLoop(true);
                std::cout << "[Anim] Switched to [" << g_currentAnimIdx << "]: " << clipNames[g_currentAnimIdx] << "\n";
            }
        }
        wasComma = g_keys[VK_OEM_COMMA];

        // Cycle Forward (Period)
        if (g_keys[VK_OEM_PERIOD] && !wasPeriod && !clipNames.empty()) {
            g_currentAnimIdx = (g_currentAnimIdx + 1) % (int)clipNames.size();
            const auto* clip = renderer.rig().bank.get(clipNames[g_currentAnimIdx].c_str());
            if (clip) {
                renderer.player().bind(&renderer.rig().rig, clip);
                renderer.player().setLoop(true);
                std::cout << "[Anim] Switched to [" << g_currentAnimIdx << "]: " << clipNames[g_currentAnimIdx] << "\n";
            }
        }
        wasPeriod = g_keys[VK_OEM_PERIOD];

        renderer.tickAnimation(dt);

        // --- 2. Camera Logic ---
        renderer.resize(g_winW, g_winH);
        UpdateCamera(dt, C);

        RMat4 view = BuildViewFromCamera(g_cam);
        float aspect = (float)g_winW / (float)g_winH;
        RMat4 proj = PerspectiveFovLH_ZO_Local(Deg2Rad(60.0f), aspect, 0.1f, 100.0f);

        // --- 3. VFX Logic ---
        if (g_keys['E'] && !wasE) {
            RVec3 start = { 0.0f, 1.4f, 0.0f };
            RVec3 dir = Normalize(RVec3{ 0, -0.5f, 1.0f });
            float maxRange = 10.0f;
            float t = IntersectFloor(start, dir);
            bool hit = (t > 0.0f && t < maxRange);
            float dist = hit ? t : maxRange;
            RVec3 end = start + dir * dist;

            renderer.vfx().SpawnLaser(start.x, start.y, start.z, end.x, end.y, end.z, 0xFF00D7FF, 0.1f, 0.15f);
            if (hit) {
                renderer.vfx().SpawnBurst(end.x, end.y, end.z, 40, 0xFFFFFFFF, 5.0f);
                std::cout << "[VFX] Sunlance HIT at " << dist << "m\n";
            }
            else {
                std::cout << "[VFX] Sunlance MISS (Max Range)\n";
            }
        }
        wasE = g_keys['E'];

        renderer.updateVFX(dt);

        // --- 4. Draw ---
        float clearColor[4] = { 0.1f, 0.1f, 0.15f, 1.0f };
        renderer.beginFrame(clearColor);

        rr::DxHandles h; renderer.getDxHandles(h);
        float bf[4] = { 0,0,0,0 };
        h.ctx->OMSetBlendState(nullptr, bf, 0xFFFFFFFF);

        RMat4 vp = proj * view;
        renderer.setViewProjCM(vp.m);

        std::array<float, 16> worldM = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        renderer.drawSkinnedAtWorld(worldM, mat, textures, true);
        renderer.drawVFX(view.m, proj.m);

        renderer.endFrame();
        Sleep(1);
    }
    return 0;
}