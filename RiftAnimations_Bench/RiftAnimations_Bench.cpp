// RiftAnimations_Bench.cpp — CPU skeleton + CPU-skinned multi-node GLB + CSV joint remap
// Build: /std:c++20 /MT /O2 /fp:precise
// Link : ozz_animation.lib; ozz_base.lib; User32.lib; Gdi32.lib

// FOR ALL SHADERS
//#pragma pack_matrix(column_major)     // enforce column-major everywhere
// ALWAYS multiply as mul(M, v) and mul(MB, A) — vector on the right
//float4 clip = mul(Camera.viewProj, mul(Object.world, float4(inPos, 1)));


#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
#include <string>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <algorithm>
#include <cfenv>
#include <xmmintrin.h>
#include <pmmintrin.h>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <cmath>
#include <fstream>
#include "bgfx/bgfx.h"
#include "include/RiftAnimations/RiftAnimations.hpp"

#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_NO_EXTERNAL_IMAGE
#include "../thirdparty/tinygltf/tiny_gltf.h"

// ---------------- CSV remap (GLB,skeleton.ozz) ----------------
static std::string trim(std::string s) {
    auto sp = [](unsigned char c) {return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && sp((unsigned char)s.back())) s.pop_back();
    size_t i = 0; while (i < s.size() && sp((unsigned char)s[i])) ++i; if (i) s.erase(0, i);
    if (!s.empty() && (s.front() == '"' || s.front() == '\'')) s.erase(0, 1);
    if (!s.empty() && (s.back() == '"' || s.back() == '\'')) s.pop_back(); return s;
}
static bool LoadRemapCSV(const std::filesystem::path& p,
    std::unordered_map<std::string, std::string>& out) {
    out.clear();
    if (!std::filesystem::exists(p)) { std::cout << "[csv] no remap.csv at " << p.string() << " (heuristics only)\n"; return false; }
    std::ifstream f(p, std::ios::binary); if (!f) { std::cerr << "[csv] open failed " << p.string() << "\n"; return false; }
    char bom[3]; f.read(bom, 3); if (!(bom[0] == (char)0xEF && bom[1] == (char)0xBB && bom[2] == (char)0xBF)) f.seekg(0);
    std::string line; size_t put = 0, ln = 0;
    while (std::getline(f, line)) {
        ++ln; if (line.empty()) continue; size_t c = line.find(','); if (c == std::string::npos) continue;
        std::string a = trim(line.substr(0, c)), b = trim(line.substr(c + 1)); if (a.empty()) continue;
        std::string low = a; std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) {return (char)std::tolower(ch); });
        if (ln == 1 && (low == "glb" || low == "glbname" || low == "source" || low == "src")) continue;
        out[a] = b; ++put;
    }
    std::cout << "[csv] loaded " << put << " row(s)\n"; return put > 0;
}

// ---------------- tinygltf helpers ----------------
static bool ReadAccessorFloats(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<float>& out) {
    if (acc.bufferView < 0 || acc.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT) return false;
    const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    int comps = acc.type == TINYGLTF_TYPE_SCALAR ? 1 : acc.type == TINYGLTF_TYPE_VEC2 ? 2 : acc.type == TINYGLTF_TYPE_VEC3 ? 3 : acc.type == TINYGLTF_TYPE_VEC4 ? 4 : acc.type == TINYGLTF_TYPE_MAT4 ? 16 : 0;
    if (!comps) return false; size_t stride = acc.ByteStride(bv) ? acc.ByteStride(bv) : comps * sizeof(float);
    size_t base = (size_t)bv.byteOffset + (size_t)acc.byteOffset, need = base + stride * (size_t)acc.count; if (need > buf.data.size()) return false;
    out.resize((size_t)acc.count * comps);
    for (size_t i = 0; i < (size_t)acc.count; ++i) std::memcpy(&out[i * comps], buf.data.data() + base + i * stride, comps * sizeof(float));
    return true;
}
template<typename T>
static bool ReadAccessorVec(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<T>& out, int comps, int ct) {
    if (acc.bufferView < 0 || acc.componentType != ct) return false;
    const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    size_t el = tinygltf::GetComponentSizeInBytes(acc.componentType); size_t stride = acc.ByteStride(bv) ? acc.ByteStride(bv) : (size_t)comps * el;
    size_t base = (size_t)bv.byteOffset + (size_t)acc.byteOffset, need = base + stride * (size_t)acc.count; if (need > buf.data.size()) return false;
    out.resize((size_t)acc.count * (size_t)comps);
    for (size_t i = 0; i < (size_t)acc.count; ++i) std::memcpy(&out[i * comps], buf.data.data() + base + i * stride, (size_t)comps * el);
    return true;
}
static bool ReadIndices(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<uint32_t>& out) {
    if (acc.bufferView < 0) return false; const auto& bv = m.bufferViews[acc.bufferView]; const auto& buf = m.buffers[bv.buffer];
    const uint8_t* src = buf.data.data() + (size_t)bv.byteOffset + (size_t)acc.byteOffset; out.resize((size_t)acc.count);
    switch (acc.componentType) {
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: for (size_t i = 0; i < (size_t)acc.count; ++i) out[i] = ((const uint8_t*)src)[i]; return true;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: { const uint16_t* p = (const uint16_t*)src; for (size_t i = 0; i < (size_t)acc.count; ++i) out[i] = p[i]; return true; }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: std::memcpy(out.data(), src, (size_t)acc.count * sizeof(uint32_t)); return true; default: return false;
    }
}

// ---------------- name canon + scoring ----------------
static std::string Canon(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    static const char* pre[] = { "mixamorig:","mixamo:","armature/","armature|","armature_","rig:","rig/","skeleton/","skeleton|","skeleton_","root/","root|","root_","def-","def_" };
    for (const char* p : pre) { size_t L = std::strlen(p); if (s.rfind(p, 0) == 0) { s.erase(0, L); break; } }
    std::string t; t.reserve(s.size()); for (char c : s) { if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) t.push_back(c); }
    return t;
}
struct ParsedName { std::string base, side; int ordinal = -1; };
static ParsedName ParseCanon(const std::string& c) {
    ParsedName o; std::string s = c; if (!s.empty() && (s.back() == 'l' || s.back() == 'r')) { o.side = s.substr(s.size() - 1); s.pop_back(); }
    size_t pos = s.size(); while (pos > 0 && std::isdigit((unsigned char)s[pos - 1])) --pos; if (pos < s.size()) { o.ordinal = std::stoi(s.substr(pos)); s.erase(pos); }
    o.base = s;
    if (o.base == "pelvis") o.base = "hips";
    else if (o.base == "clavicle") o.base = "shoulder";
    else if (o.base == "upperarm") o.base = "arm";
    else if (o.base == "lowerarm") o.base = "forearm";
    else if (o.base == "calf") o.base = "shin";
    else if (o.base == "ball" || o.base == "ballleaf") o.base = "toe";
    else if (o.base == "neck01") o.base = "neck";
    return o;
}
static bool BaseOrSyn(const std::string& ozz, const std::string& b) {
    if (ozz.find(b) != std::string::npos) return true;
    if (b == "hips") return ozz.find("pelvis") != std::string::npos || ozz.find("hip") != std::string::npos;
    if (b == "shoulder") return ozz.find("clavicle") != std::string::npos || ozz.find("shoulder") != std::string::npos;
    if (b == "arm") return ozz.find("upperarm") != std::string::npos || ozz.find("arm") != std::string::npos;
    if (b == "forearm") return ozz.find("lowerarm") != std::string::npos || ozz.find("forearm") != std::string::npos;
    if (b == "shin") return ozz.find("calf") != std::string::npos || ozz.find("shin") != std::string::npos || ozz.find("leg") != std::string::npos;
    if (b == "toe") return ozz.find("toe") != std::string::npos || ozz.find("ball") != std::string::npos;
    if (b == "thigh") return ozz.find("thigh") != std::string::npos || ozz.find("upperleg") != std::string::npos || ozz.find("upleg") != std::string::npos;
    return false;
}

// Add this helper
static char SideTag(const std::string& s_canon) {
    if (!s_canon.empty()) {
        char last = s_canon.back();             // our Canon() puts ".L/.R/_l/_r" at the end → "…l"/"…r"
        if (last == 'l' || last == 'r') return last;
    }
    if (s_canon.find("left") != std::string::npos)  return 'l';
    if (s_canon.find("right") != std::string::npos)  return 'r';
    return 0;  // no side encoded
}

// Replace your ScoreMatch with this one
static int ScoreMatch(const std::string& ozzCanon, const ParsedName& q) {
    int s = 0;

    // Hard gate by side: if GLB asks for L/R and Ozz says the opposite, reject.
    if (!q.side.empty()) {
        char oz = SideTag(ozzCanon);
        if (oz && oz != q.side[0]) return -999;                // wrong side → impossible
        s += (oz == q.side[0]) ? 8 : 1;                        // explicit side >> neutral
    }
    else {
        s += 1;                                                // no side requested
    }

    // Base name / synonyms
    if (BaseOrSyn(ozzCanon, q.base)) s += 6;

    // Ordinal (01/02/03) if present
    if (q.ordinal > 0) {
        std::string n = std::to_string(q.ordinal);
        if (ozzCanon.find(n) != std::string::npos) s += 2;
    }
    else {
        s += 1;
    }

    // Exact base-only match bonus
    if (ozzCanon == q.base) s += 2;

    return s;
}


// Key state helper (async, good for realtime loops)
static inline bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
// live key state (set in WndProc, read in the main loop)
static unsigned char g_key[256] = { 0 };
static inline bool kd(int vk) { return g_key[vk] != 0; }

// ---------------- minimal math (column-major) ----------------
struct Mat4 { float m[16]; };
struct Vec3 { float x, y, z; };
static Mat4 Mul(const Mat4& A, const Mat4& B) { Mat4 R{}; for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) R.m[c * 4 + r] = A.m[0 * 4 + r] * B.m[c * 4 + 0] + A.m[1 * 4 + r] * B.m[c * 4 + 1] + A.m[2 * 4 + r] * B.m[c * 4 + 2] + A.m[3 * 4 + r] * B.m[c * 4 + 3]; return R; }
static Vec3 TransformPoint(const Mat4& M, const Vec3& v) { float X = M.m[0] * v.x + M.m[4] * v.y + M.m[8] * v.z + M.m[12]; float Y = M.m[1] * v.x + M.m[5] * v.y + M.m[9] * v.z + M.m[13]; float Z = M.m[2] * v.x + M.m[6] * v.y + M.m[10] * v.z + M.m[14]; float W = M.m[3] * v.x + M.m[7] * v.y + M.m[11] * v.z + M.m[15]; if (W != 0.f) { X /= W; Y /= W; Z /= W; } return { X,Y,Z }; }

static Mat4 Perspective(float fovy, float aspect, float zn, float zf) { const float f = 1.0f / std::tan((fovy * 3.1415926535f / 180.f) * 0.5f); Mat4 M{}; M.m[0] = f / aspect; M.m[5] = f; M.m[10] = (zf + zn) / (zn - zf); M.m[11] = (2 * zf * zn) / (zn - zf); M.m[14] = -1; return M; }
static Mat4 LookAt(const Vec3& eye, const Vec3& at, const Vec3& up)
{
    // Right-handed, -Z forward (matches your perspective & fwd vector)
    Vec3 f{ at.x - eye.x, at.y - eye.y, at.z - eye.z };
    float fl = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z); f.x /= fl; f.y /= fl; f.z /= fl;

    Vec3 s{ f.y * up.z - f.z * up.y, f.z * up.x - f.x * up.z, f.x * up.y - f.y * up.x };
    float sl = std::sqrt(s.x * s.x + s.y * s.y + s.z * s.z); s.x /= sl; s.y /= sl; s.z /= sl;

    Vec3 u{ s.y * f.z - s.z * f.y, s.z * f.x - s.x * f.z, s.x * f.y - s.y * f.x };

    Mat4 M{};
    // columns: [s u -f]
    M.m[0] = s.x;  M.m[1] = s.y;  M.m[2] = s.z;  M.m[3] = 0.0f;
    M.m[4] = u.x;  M.m[5] = u.y;  M.m[6] = u.z;  M.m[7] = 0.0f;
    M.m[8] = -f.x; M.m[9] = -f.y; M.m[10] = -f.z; M.m[11] = 0.0f;

    // translation is the 4th column in column-major
    M.m[12] = -(s.x * eye.x + s.y * eye.y + s.z * eye.z);
    M.m[13] = -(u.x * eye.x + u.y * eye.y + u.z * eye.z);
    M.m[14] = (f.x * eye.x + f.y * eye.y + f.z * eye.z);
    M.m[15] = 1.0f;
    return M;
}
static Vec3 ExtractTranslation(const ozz::math::Float4x4& M) { float a[16]; std::memcpy(a, &M, sizeof(float) * 16); return { a[12],a[13],a[14] }; }
static float g_camDist = 8.0f;      // how far back the chase cam sits
static float g_camHeightOff = 0.6f; // slight height above target
static float g_fovDeg = 65.0f;      // field of view
// ---- Free camera & debug toggles ----
static bool  g_freeCam = true;       // start in free-fly mode (toggle with H)
static bool  g_mouseLook = false;
static POINT g_lastMouse = { 0,0 };
static float g_yaw = 0.0f, g_pitch = 0.0f;
static Vec3  g_camPos{ 0.0f, 1.6f, 6.0f };
static float g_moveSpeed = 4.0f;     // Shift doubles, Ctrl halves

static bool  g_ignoreNode = true;    // N toggles: ignore GLB nodeWorld (prevents double transform)
static int   g_wireStep = 2;         // draw 1 of every N triangles; J++ / U--

// title throttle (avoid spamming SetWindowText every frame)
static int   g_titleTick = 0;

// ---------------- app/window ----------------
struct App {
    HWND hwnd = nullptr; int width = 1280, height = 720; bool running = true;
    RF::RigPackage pkg; std::vector<std::string> clips; size_t ci = 0; RF::Player player; bool paused = false; float speed = 1.0f;
    Vec3 camEye{ 0,1.4f,4.0f }, camAt{ 0,1.1f,0.0f }, camUp{ 0,1.0f,0.0f };
} g_app;
struct BackBuffer { HDC dc = nullptr; HBITMAP bmp = nullptr, old = nullptr; int w = 0, h = 0; } g_bb;
static void BBResize(HWND hwnd, int w, int h) {
    if (w <= 0 || h <= 0) return; if (g_bb.dc) { SelectObject(g_bb.dc, g_bb.old); DeleteObject(g_bb.bmp); DeleteDC(g_bb.dc); g_bb = {}; }
    HDC wnd = GetDC(hwnd); g_bb.dc = CreateCompatibleDC(wnd); g_bb.bmp = CreateCompatibleBitmap(wnd, w, h); g_bb.old = (HBITMAP)SelectObject(g_bb.dc, g_bb.bmp); g_bb.w = w; g_bb.h = h; ReleaseDC(hwnd, wnd);
}
static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
static HWND CreateSimpleWindow(int w, int h) {
    WNDCLASS wc{}; wc.style = CS_OWNDC; wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandle(nullptr); wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"RiftAnimBenchWnd"; RegisterClass(&wc); RECT rc{ 0,0,w,h }; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    return CreateWindow(wc.lpszClassName, L"RiftAnimations Bench (CPU Skinned)", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
}
static bool g_showMesh = true, g_showSkeleton = true, g_bindPreview = false, g_useOzzInv = true;
static std::vector<ozz::math::Float4x4> g_ozzBindWorld; static int g_hipsIndex = 0;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(w) != WA_INACTIVE) {
            SetActiveWindow(h);
            SetFocus(h);
        }
        return 0;
    case WM_CLOSE: case WM_DESTROY: g_app.running = false; PostQuitMessage(0); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_RBUTTONDOWN:
        // Activate & focus first, then capture
        SetForegroundWindow(h);
        SetActiveWindow(h);
        SetFocus(h);

        g_mouseLook = true;
        ShowCursor(FALSE);
        SetCapture(h);

        g_lastMouse.x = LOWORD(l);
        g_lastMouse.y = HIWORD(l);
        return 0;

    case WM_RBUTTONUP:
        g_mouseLook = false;
        ReleaseCapture(); ShowCursor(TRUE);
        return 0;
    case WM_MOUSEMOVE:
        if (g_mouseLook) {
            POINT p; p.x = LOWORD(l); p.y = HIWORD(l);
            float dx = float(p.x - g_lastMouse.x);
            float dy = float(p.y - g_lastMouse.y);
            g_lastMouse = p;
            g_yaw += dx * 0.0025f;
            g_pitch -= dy * 0.0020f;
            const float kPi_2 = 1.5707963f;
            if (g_pitch > kPi_2 * 0.99f) g_pitch = kPi_2 * 0.99f;
            if (g_pitch < -kPi_2 * 0.99f) g_pitch = -kPi_2 * 0.99f;
        }
        return 0;

    case WM_KEYDOWN: {
        const UINT vk = (UINT)w & 0xFF;
        g_key[vk] = 1;

        const bool firstPress = ((l & 0x40000000) == 0); // bit 30 = previous key state
        switch (vk) {
        case VK_ESCAPE: if (firstPress) { g_app.running = false; PostQuitMessage(0); } break;
        case VK_SPACE:  if (firstPress) g_app.paused = !g_app.paused;  break;
        case VK_OEM_MINUS: if (firstPress) g_app.speed = std::max(0.05f, g_app.speed - 0.1f); break;
        case VK_OEM_PLUS:  if (firstPress) g_app.speed = std::min(4.0f, g_app.speed + 0.1f); break;
        case 'R': if (firstPress) g_app.player.seekNormalized(0.0f); break;
        case 'M': if (firstPress) g_showMesh = !g_showMesh;   break;
        case 'G': if (firstPress) g_showSkeleton = !g_showSkeleton; break;
        case 'B': if (firstPress) g_bindPreview = !g_bindPreview; break;
        case 'C': if (firstPress) g_useOzzInv = !g_useOzzInv; break;
        case VK_OEM_PERIOD: if (firstPress && !g_app.clips.empty()) {
            g_app.ci = (g_app.ci + 1) % g_app.clips.size();
            if (auto* c = g_app.pkg.bank.get(g_app.clips[g_app.ci])) g_app.player.bind(&g_app.pkg.rig, c);
        } break;
        case VK_OEM_COMMA: if (firstPress && !g_app.clips.empty()) {
            g_app.ci = (g_app.ci + g_app.clips.size() - 1) % g_app.clips.size();
            if (auto* c = g_app.pkg.bank.get(g_app.clips[g_app.ci])) g_app.player.bind(&g_app.pkg.rig, c);
        } break;
        case VK_OEM_4: if (firstPress) g_camDist = std::max(0.5f, g_camDist - 0.5f); break; // [
        case VK_OEM_6: if (firstPress) g_camDist = std::min(60.0f, g_camDist + 0.5f); break; // ]
        case 'F': if (firstPress) {
            bool dec = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            g_fovDeg = std::clamp(g_fovDeg + (dec ? -5.0f : 5.0f), 30.0f, 100.0f);
        } break;
        case 'H': if (firstPress) g_freeCam = !g_freeCam;   break;
        case 'N': if (firstPress) g_ignoreNode = !g_ignoreNode; break;
        case 'J': if (firstPress) g_wireStep = std::min(16, g_wireStep * 2); break;
        case 'U': if (firstPress) g_wireStep = std::max(1, g_wireStep / 2); break;
        }
    } break;

    case WM_KEYUP: {
        const UINT vk = (UINT)w & 0xFF;
        g_key[vk] = 0;
    } break;

    case WM_SIZE: g_app.width = LOWORD(l); g_app.height = HIWORD(l); BBResize(h, g_app.width, g_app.height); return 0;
    } return DefWindowProc(h, m, w, l);
}

// ---------------- determinism helpers ----------------
static void InitDeterministicFP() { std::fesetround(FE_TONEAREST); std::feclearexcept(FE_ALL_EXCEPT); _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON); }
static uint64_t fnv1a64(const void* d, size_t n) { const uint8_t* p = (const uint8_t*)d; uint64_t h = 1469598103934665603ull; while (n--) { h ^= *p++; h *= 1099511628211ull; } return h; }
static uint64_t HashPalette(const ozz::math::Float4x4* m, int c) { return (!m || c <= 0) ? 0 : fnv1a64(m, sizeof(ozz::math::Float4x4) * (size_t)c); }
static uint64_t RunClip(RF::Player& p, float dt, int frames) { uint64_t h = 0; for (int i = 0; i < frames; ++i) { p.tick(dt); h ^= HashPalette(p.palette(), p.paletteSize()); h = (h << 13) | (h >> 51); } return h; }
static void PrintResult(const std::string& n, uint64_t h1, uint64_t h2) { std::cout << std::left << std::setw(28) << n << "  pass1=0x" << std::hex << h1 << "  pass2=0x" << h2 << "  " << (h1 == h2 ? "[OK]" : "[DRIFT]") << std::dec << "\n"; }

// ---------------- GDI drawing ----------------
static void Clear(HDC hdc, COLORREF color, int w, int h) { HBRUSH b = CreateSolidBrush(color); RECT r{ 0,0,w,h }; FillRect(hdc, &r, b); DeleteObject(b); }
static POINT ToScreen(const Vec3& ndc, int w, int h) { POINT p; p.x = int((ndc.x * 0.5f + 0.5f) * float(w)); p.y = int(((-ndc.y) * 0.5f + 0.5f) * float(h)); return p; }
static void DrawCircle(HDC hdc, POINT c, int r, COLORREF col) { HBRUSH b = CreateSolidBrush(col); HBRUSH old = (HBRUSH)SelectObject(hdc, b); HPEN pen = CreatePen(PS_SOLID, 1, col); HPEN oldp = (HPEN)SelectObject(hdc, pen); Ellipse(hdc, c.x - r, c.y - r, c.x + r, c.y + r); SelectObject(hdc, old); DeleteObject(b); SelectObject(hdc, oldp); DeleteObject(pen); }
static void DrawLine(HDC hdc, POINT a, POINT b, COLORREF col, int thick = 1) { HPEN pen = CreatePen(PS_SOLID, thick, col); HPEN old = (HPEN)SelectObject(hdc, pen); MoveToEx(hdc, a.x, a.y, nullptr); LineTo(hdc, b.x, b.y); SelectObject(hdc, old); DeleteObject(pen); }

// ---------------- CPU model ----------------
// ---------------- CPU model ----------------
struct BindVertex { float px, py, pz; uint16_t j0, j1, j2, j3; float w0, w1, w2, w3; };

struct CpuPart {
    std::vector<BindVertex>        verts;
    std::vector<uint32_t>          idx;
    ozz::math::Float4x4            nodeWorld = ozz::math::Float4x4::identity();
    int                             skinSlot = -1; // index into model.invBindGLB_slots
};

struct CpuModel {
    std::vector<CpuPart>                               parts;
    std::vector<std::vector<ozz::math::Float4x4>>      invBindGLB_slots; // one per skin
    std::vector<ozz::math::Float4x4>                   invBindOZZ;       // same for all (ozz rest-pose)
    int                                                jointCount = 0;
    bool                                               loaded = false;
};

// --- GPU skinning vertex ----
struct GpuVertex {
    float   px, py, pz;       // position
    uint8_t j0, j1, j2, j3;   // bone indices (0..255)
    float   w0, w1, w2, w3;   // bone weights
};

// One-time vertex layout (lazy init) — no global statements.
static bgfx::VertexLayout& SkinLayout()
{
    static bgfx::VertexLayout s;
    static bool inited = false;
    if (!inited) {
        s.begin()
         .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
         // Indices must NOT be normalized, and should be integer:
         .add(bgfx::Attrib::Indices,  4, bgfx::AttribType::Uint8, false /*normalized*/, true /*asInt*/)
         .add(bgfx::Attrib::Weight,   4, bgfx::AttribType::Float)
         .end();
        inited = true;
    }
    return s;
}

// Build VB/IB for one CpuPart.
static void BuildBgfxBuffersFromPart(const CpuPart& src,
                                     bgfx::VertexBufferHandle& outVb,
                                     bgfx::IndexBufferHandle&  outIb)
{
    std::vector<GpuVertex> gpu;
    gpu.resize(src.verts.size());
    for (size_t i = 0; i < src.verts.size(); ++i) {
        const auto& s = src.verts[i];
        GpuVertex d;
        d.px = s.px; d.py = s.py; d.pz = s.pz;
        d.j0 = (uint8_t)std::min<uint16_t>(s.j0, 255);
        d.j1 = (uint8_t)std::min<uint16_t>(s.j1, 255);
        d.j2 = (uint8_t)std::min<uint16_t>(s.j2, 255);
        d.j3 = (uint8_t)std::min<uint16_t>(s.j3, 255);
        d.w0 = s.w0; d.w1 = s.w1; d.w2 = s.w2; d.w3 = s.w3;
        gpu[i] = d;
    }

    const bgfx::Memory* vbMem = bgfx::copy(gpu.data(), (uint32_t)(gpu.size() * sizeof(GpuVertex)));
    outVb = bgfx::createVertexBuffer(vbMem, SkinLayout());

    // Your indices are uint32_t; tell bgfx that explicitly.
    const bgfx::Memory* ibMem = bgfx::copy(src.idx.data(), (uint32_t)(src.idx.size() * sizeof(uint32_t)));
    outIb = bgfx::createIndexBuffer(ibMem, BGFX_BUFFER_INDEX32);
}

// Simple container to keep handles per-part (optional, but handy).
struct GpuPartBuf {
    bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
    uint32_t                 indexCount = 0;
};


static ozz::math::Float4x4 MatFrom(const float* m16) { ozz::math::Float4x4 M; std::memcpy(&M, m16, sizeof(float) * 16); return M; }
static void BuildOzzBindWorld(const ozz::animation::Skeleton& skel, std::vector<ozz::math::Float4x4>& out) {
    const int n = skel.num_joints(); out.resize(n); ozz::animation::LocalToModelJob l2m; l2m.skeleton = &skel; l2m.input = skel.joint_rest_poses(); l2m.output = ozz::span<ozz::math::Float4x4>(out.data(), out.size()); (void)l2m.Run();
}
static std::string RedirectLeafCanon(std::string c) {
    auto rep = [&](const char* suf, const char* to) { size_t L = strlen(suf); if (c.size() >= L && c.compare(c.size() - L, L, suf) == 0) { c.replace(c.size() - L, L, to); return true; } return false; };
    if (rep("04leafl", "03l") || rep("04leafr", "03r")) return c; if (rep("ballleafl", "balll") || rep("ballleafr", "ballr")) return c; return c;
}

// ---- node matrices (world) ----
static void NodeLocalMatrix(const tinygltf::Node& nd, float M[16]) {
    if (!nd.matrix.empty() && nd.matrix.size() == 16) { for (int i = 0; i < 16; ++i) M[i] = (float)nd.matrix[i]; return; }
    // T * R(quat) * S  (column-major)
    float T[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float R[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float S[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    if (nd.translation.size() == 3) { T[12] = (float)nd.translation[0]; T[13] = (float)nd.translation[1]; T[14] = (float)nd.translation[2]; }
    if (nd.rotation.size() == 4) {
        float x = (float)nd.rotation[0], y = (float)nd.rotation[1], z = (float)nd.rotation[2], w = (float)nd.rotation[3];
        float xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z, wx = w * x, wy = w * y, wz = w * z;
        R[0] = 1 - 2 * (yy + zz); R[4] = 2 * (xy - wz);   R[8] = 2 * (xz + wy);
        R[1] = 2 * (xy + wz);   R[5] = 1 - 2 * (xx + zz); R[9] = 2 * (yz - wx);
        R[2] = 2 * (xz - wy);   R[6] = 2 * (yz + wx);   R[10] = 1 - 2 * (xx + yy);
    }
    if (nd.scale.size() == 3) { S[0] = (float)nd.scale[0]; S[5] = (float)nd.scale[1]; S[10] = (float)nd.scale[2]; }
    float TR[16], TRS[16];
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) TR[c * 4 + r] = T[0 * 4 + r] * R[c * 4 + 0] + T[1 * 4 + r] * R[c * 4 + 1] + T[2 * 4 + r] * R[c * 4 + 2] + T[3 * 4 + r] * R[c * 4 + 3];
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) TRS[c * 4 + r] = TR[0 * 4 + r] * S[c * 4 + 0] + TR[1 * 4 + r] * S[c * 4 + 1] + TR[2 * 4 + r] * S[c * 4 + 2] + TR[3 * 4 + r] * S[c * 4 + 3];
    std::memcpy(M, TRS, sizeof(TRS));
}
static void BuildWorldMatrices(const tinygltf::Model& model, std::vector<ozz::math::Float4x4>& worldOut) {
    size_t N = model.nodes.size(); worldOut.resize(N);
    std::vector<int> parent(N, -1);
    for (size_t i = 0; i < N; ++i) for (int ch : model.nodes[i].children) if ((size_t)ch < N) parent[ch] = (int)i;
    std::vector<float> local(16 * N), world(16 * N);
    for (size_t i = 0; i < N; ++i) NodeLocalMatrix(model.nodes[i], &local[16 * i]);
    auto MulCM = [&](const float* A, const float* B, float* R) { for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) R[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3]; };
    for (size_t i = 0; i < N; ++i) {
        if (parent[i] < 0) std::memcpy(&world[16 * i], &local[16 * i], sizeof(float) * 16);
        else { float* dst = &world[16 * i]; float tmp[16]; MulCM(&world[16 * (size_t)parent[i]], &local[16 * i], tmp); std::memcpy(dst, tmp, sizeof(tmp)); }
        worldOut[i] = MatFrom(&world[16 * i]);
    }
}

// ---- GLB loader: aggregate ALL skins and ALL nodes that reference them
static bool LoadGLBToCpuModel(const std::filesystem::path& glbPath,
    const ozz::animation::Skeleton& ozzSkel,
    const std::unordered_map<std::string, std::string>& csvRawMap,
    CpuModel& out)
{
    tinygltf::TinyGLTF loader; tinygltf::Model model; std::string err, wrn;
    if (!loader.LoadBinaryFromFile(&model, &err, &wrn, glbPath.string())) { std::cerr << "tinygltf failed: " << err << "\n"; return false; }
    if (model.nodes.empty()) { std::cerr << "GLB has no nodes\n"; return false; }

    // World matrices for all nodes (for rigid transforms of each skinned node)
    std::vector<ozz::math::Float4x4> nodeWorld; BuildWorldMatrices(model, nodeWorld);

    // OZZ canon maps
    const int ozzJ = ozzSkel.num_joints();
    std::vector<std::string> ozzCanonByIndex(ozzJ);
    std::unordered_map<std::string, int> ozzMap;
    {
        auto names = ozzSkel.joint_names();
        for (int i = 0; i < ozzJ; ++i) { std::string c = Canon(names[i]); ozzCanonByIndex[i] = c; ozzMap.emplace(c, i); }
    }

    // Hips index for fallbacks
    int hipsIndex = 0; if (auto it = ozzMap.find("hips"); it != ozzMap.end()) hipsIndex = it->second; else if (auto it = ozzMap.find("pelvis"); it != ozzMap.end()) hipsIndex = it->second;

    // Canonical CSV map -> OZZ joint index
    std::unordered_map<std::string, int> csvCanon2Ozz;
    if (!csvRawMap.empty()) {
        for (auto& kv : csvRawMap) {
            std::string g = Canon(kv.first);
            std::string o = Canon(kv.second);
            if (o == "na" || o == "n/a" || o == "none" || o == "null" || o.empty()) { csvCanon2Ozz[g] = -1; continue; }
            auto it = ozzMap.find(o);
            if (it != ozzMap.end()) csvCanon2Ozz[g] = it->second;
            else {
                ParsedName q = ParseCanon(o);
                int best = -1, scb = -100000;
                for (int oi = 0; oi < ozzJ; ++oi) { int sc = ScoreMatch(ozzCanonByIndex[oi], q); if (sc > scb) { scb = sc; best = oi; } }
                if (best >= 0 && scb >= 6) csvCanon2Ozz[g] = best;
            }
        }
    }

    out.parts.clear();
    out.invBindGLB_slots.clear();
    out.jointCount = ozzJ;

    // Map GLTF skin index -> slot index in out.invBindGLB_slots
    std::unordered_map<int, int> skinToSlot;

    // Pre-scan which skins are actually referenced by any node with skinned prims
    std::unordered_set<int> usedSkins;
    for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
        const auto& nd = model.nodes[ni];
        if (nd.mesh < 0 || nd.skin < 0) continue;
        const auto& me = model.meshes[nd.mesh];
        for (const auto& p : me.primitives) {
            if (p.attributes.count("JOINTS_0") && p.attributes.count("WEIGHTS_0")) { usedSkins.insert(nd.skin); break; }
        }

    }

    if (usedSkins.empty()) { std::cerr << "[mesh] no skinned primitives in GLB.\n"; out.loaded = false; return true; }

    // For each used skin: build GLB->OZZ remap and an OZZ-ordered invBind array, then add all nodes using that skin.
    for (int skinIndex : usedSkins) {
        const auto& skin = model.skins[skinIndex];
        if (skin.inverseBindMatrices < 0) { std::cerr << "[skin " << skinIndex << "] missing inverseBindMatrices, skipping\n"; continue; }

        const auto& accIBM = model.accessors[skin.inverseBindMatrices];
        if (accIBM.type != TINYGLTF_TYPE_MAT4 || accIBM.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT) { std::cerr << "[skin " << skinIndex << "] inverseBindMatrices not mat4 float\n"; continue; }

        std::vector<float> ibm; if (!ReadAccessorFloats(model, accIBM, ibm)) { std::cerr << "[skin " << skinIndex << "] IBM read failed\n"; continue; }
        const int glbJointCount = (int)accIBM.count;
        // Map GLB node id -> skin joint index and skin-joint parent map
        std::unordered_map<int, int> nodeToSkinIndex;
        nodeToSkinIndex.reserve(glbJointCount);
        for (int t = 0; t < glbJointCount; ++t) nodeToSkinIndex[skin.joints[t]] = t;

        // Build node -> parentNode (once) using the model graph
        std::vector<int> nodeParent(model.nodes.size(), -1);
        for (size_t ni = 0; ni < model.nodes.size(); ++ni)
            for (int ch : model.nodes[ni].children) if ((size_t)ch < model.nodes.size())
                nodeParent[ch] = (int)ni;

        // For each skin joint, find its parent joint *within the same skin*
        std::vector<int> skinParent(glbJointCount, -1);
        for (int t = 0; t < glbJointCount; ++t) {
            int node = skin.joints[t];
            int pNode = nodeParent[node];
            auto it = nodeToSkinIndex.find(pNode);
            if (it != nodeToSkinIndex.end()) skinParent[t] = it->second;
        }

        // Build GLB->OZZ joint map for this skin
        std::vector<int> glbToOzz(glbJointCount, -1);
        int mapped = 0; std::vector<std::string> sampleUn;
        for (int gj = 0; gj < glbJointCount; ++gj) {
            int nodeJ = skin.joints[gj];
            std::string raw = (nodeJ >= 0 && nodeJ < (int)model.nodes.size()) ? model.nodes[nodeJ].name : std::string();
            std::string cg = Canon(raw);
            int target = -1;

            // CSV explicit
            if (auto it = csvCanon2Ozz.find(cg); it != csvCanon2Ozz.end()) target = it->second;

            // leaf redirect (CSV or heuristic)
            if (target < 0) {
                std::string red = RedirectLeafCanon(cg);
                if (red != cg) {
                    if (auto it2 = csvCanon2Ozz.find(red); it2 != csvCanon2Ozz.end()) target = it2->second;
                    if (target < 0) {
                        ParsedName q = ParseCanon(red); int best = -1, scb = -100000;
                        for (int oi = 0; oi < ozzJ; ++oi) { int sc = ScoreMatch(ozzCanonByIndex[oi], q); if (sc > scb) { scb = sc; best = oi; } }
                        if (best >= 0 && scb >= 6) target = best;
                    }
                }
            }

            // heuristic
            if (target < 0) { if (auto ex = ozzMap.find(cg); ex != ozzMap.end()) target = ex->second; }
            if (target < 0) {
                ParsedName q = ParseCanon(cg); int best = -1, scb = -100000;
                for (int oi = 0; oi < ozzJ; ++oi) { int sc = ScoreMatch(ozzCanonByIndex[oi], q); if (sc > scb) { scb = sc; best = oi; } }
                if (best >= 0 && scb >= 7) target = best;
            }

            glbToOzz[gj] = target;
            if (target >= 0) ++mapped; else if ((int)sampleUn.size() < 24) sampleUn.push_back(raw);
        }
        std::cout << "[skin " << skinIndex << "] mapped " << mapped << " / " << glbJointCount << " joints.\n";
        if (!sampleUn.empty()) { std::cout << "  sample unmapped:\n"; for (auto& s : sampleUn) std::cout << "    - " << s << "\n"; }
        // Debug: dump the right arm chain mapping to confirm L/R is clean
        auto ozName = [&](int oi)->const char* {
            return (oi >= 0 && oi < ozzJ) ? ozzSkel.joint_names()[oi] : "(unmapped)";
            };
        for (int gj = 0; gj < glbJointCount; ++gj) {
            int nodeJ = skin.joints[gj];
            std::string raw = (nodeJ >= 0 && nodeJ < (int)model.nodes.size()) ? model.nodes[nodeJ].name : std::string();
            std::string cg = Canon(raw);
            if (cg.find("shoulder") != std::string::npos ||
                cg.find("upperarm") != std::string::npos ||
                cg.find("lowerarm") != std::string::npos ||
                cg.find("hand") != std::string::npos) {
                char sd = SideTag(cg);
                if (sd == 'r') {
                    std::cout << "    [map] GLB " << raw
                        << "  →  OZZ " << ozName(glbToOzz[gj])
                        << " (" << glbToOzz[gj] << ")\n";
                }
            }
        }

        // OZZ-ordered invBind for THIS skin
        std::vector<ozz::math::Float4x4> invBindGLB(ozzJ, ozz::math::Float4x4::identity());
        for (int gj = 0; gj < glbJointCount; ++gj) { int oi = glbToOzz[gj]; if (oi >= 0) invBindGLB[oi] = MatFrom(&ibm[gj * 16]); }
        // ---------- Pre-pass: count actual influence usage per GLB joint ----------
        std::vector<uint32_t> usedByJoint(glbJointCount, 0);

        for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
            const auto& nd = model.nodes[ni];
            if (nd.skin != skinIndex || nd.mesh < 0) continue;
            const auto& me = model.meshes[nd.mesh];

            for (const auto& prim : me.primitives) {
                auto itPos = prim.attributes.find("POSITION");
                auto itJ = prim.attributes.find("JOINTS_0");
                auto itW = prim.attributes.find("WEIGHTS_0");
                if (itPos == prim.attributes.end() || itJ == prim.attributes.end() || itW == prim.attributes.end()) continue;

                const auto& accJ = model.accessors[itJ->second];
                const auto& accW = model.accessors[itW->second];

                std::vector<uint16_t> j16;
                if (accJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                    if (!ReadAccessorVec<uint16_t>(model, accJ, j16, 4, TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)) continue;
                }
                else if (accJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
                    std::vector<uint8_t> j8;
                    if (!ReadAccessorVec<uint8_t>(model, accJ, j8, 4, TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)) continue;
                    j16.resize(j8.size()); for (size_t i = 0; i < j8.size(); ++i) j16[i] = j8[i];
                }
                else continue;

                std::vector<float> wts;
                if (!ReadAccessorFloats(model, accW, wts) || accW.type != TINYGLTF_TYPE_VEC4) continue;

                const size_t vcount = (j16.size() / 4);
                for (size_t i = 0; i < vcount; ++i) {
                    uint16_t gj0 = j16[i * 4 + 0], gj1 = j16[i * 4 + 1], gj2 = j16[i * 4 + 2], gj3 = j16[i * 4 + 3];
                    float    w0 = wts[i * 4 + 0], w1 = wts[i * 4 + 1], w2 = wts[i * 4 + 2], w3 = wts[i * 4 + 3];
                    if (gj0 < glbJointCount && w0 > 0) ++usedByJoint[gj0];
                    if (gj1 < glbJointCount && w1 > 0) ++usedByJoint[gj1];
                    if (gj2 < glbJointCount && w2 > 0) ++usedByJoint[gj2];
                    if (gj3 < glbJointCount && w3 > 0) ++usedByJoint[gj3];
                }
            }

        }
        // Try to repair weighted but unmapped joints by remapping to nearest mapped ancestor
        for (int gj = 0; gj < glbJointCount; ++gj) {
            if (usedByJoint[gj] && glbToOzz[gj] < 0) {
                int a = skinParent[gj];
                while (a >= 0 && glbToOzz[a] < 0) a = skinParent[a];
                if (a >= 0) {
                    glbToOzz[gj] = glbToOzz[a];
                    const int nodeJ = skin.joints[gj];
                    const int nodeA = skin.joints[a];
                    std::cout << "[remap] fallback '" << model.nodes[nodeJ].name
                        << "' -> ancestor '" << model.nodes[nodeA].name << "'\n";
                }
            }
        }

        // Final notice if anything remains weighted but unmapped (very rare now)
        for (int gj = 0; gj < glbJointCount; ++gj) {
            if (usedByJoint[gj] && glbToOzz[gj] < 0) {
                const int node = skin.joints[gj];
                const std::string& nm = model.nodes[node].name;
                std::cout << "[warn] joint '" << nm
                    << "' has " << usedByJoint[gj]
                    << " weighted verts but is unmapped; last-resort hips fallback.\n";
            }
        }

        int slot = (int)out.invBindGLB_slots.size();
        out.invBindGLB_slots.push_back(std::move(invBindGLB));
        skinToSlot.emplace(skinIndex, slot);

        // Add all nodes that reference this skin (with skinned prims)
        for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
            const auto& nd = model.nodes[ni]; if (nd.skin != skinIndex || nd.mesh < 0) continue;
            const auto& me = model.meshes[nd.mesh];

            CpuPart part; part.nodeWorld = nodeWorld[ni]; part.skinSlot = slot;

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
                    BindVertex v{}; v.px = pos[i * 3 + 0]; v.py = pos[i * 3 + 1]; v.pz = pos[i * 3 + 2];
                    uint16_t gj[4] = { j16[i * 4 + 0], j16[i * 4 + 1], j16[i * 4 + 2], j16[i * 4 + 3] };
                    float    wt[4] = { wts[i * 4 + 0], wts[i * 4 + 1], wts[i * 4 + 2], wts[i * 4 + 3] };
                    int oj[4] = { -1,-1,-1,-1 }; bool any = false;
                    for (int k = 0; k < 4; ++k) { int m = (gj[k] < glbJointCount) ? glbToOzz[gj[k]] : -1; oj[k] = m; if (m < 0 || wt[k] <= 0.f) wt[k] = 0.f; else any = true; }
                    if (!any) { oj[0] = hipsIndex; wt[0] = 1.f; oj[1] = oj[2] = oj[3] = hipsIndex; wt[1] = wt[2] = wt[3] = 0.f; }
                    float s = wt[0] + wt[1] + wt[2] + wt[3]; if (s <= 0.f) s = 1.f; wt[0] /= s; wt[1] /= s; wt[2] /= s; wt[3] /= s;
                    v.j0 = (uint16_t)std::max(0, oj[0]); v.w0 = wt[0];
                    v.j1 = (uint16_t)std::max(0, oj[1]); v.w1 = wt[1];
                    v.j2 = (uint16_t)std::max(0, oj[2]); v.w2 = wt[2];
                    v.j3 = (uint16_t)std::max(0, oj[3]); v.w3 = wt[3];
                    part.verts[base + i] = v;
                }

                size_t old = part.idx.size(); part.idx.resize(old + idx.size());
                for (size_t i = 0; i < idx.size(); ++i) part.idx[old + i] = (uint32_t)base + idx[i];
            }

            if (!part.verts.empty() && !part.idx.empty())
                out.parts.push_back(std::move(part));
        }
    }

    if (out.parts.empty()) { std::cerr << "[mesh] no skinned parts across all skins; mesh disabled.\n"; out.loaded = false; return true; }

    out.loaded = true;
    std::cout << "[ok] GLB aggregated: skins=" << out.invBindGLB_slots.size()
        << " parts=" << out.parts.size() << " joints(ozz)=" << out.jointCount << "\n";
    return true;
}


// ---------------- CPU skinning & draw ----------------
static void ComputeMskin(std::vector<ozz::math::Float4x4>& Mskin,
    const ozz::math::Float4x4* model, const std::vector<ozz::math::Float4x4>& invBind,
    const ozz::math::Float4x4& node, int jointCount) {
    Mskin.resize(jointCount);
    for (int j = 0; j < jointCount; ++j) {
        float A[16], B[16], AB[16], N[16], R[16]; std::memcpy(A, &model[j], sizeof(A)); std::memcpy(B, &invBind[j], sizeof(B));
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) AB[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3];
        std::memcpy(N, &node, sizeof(N));
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) R[c * 4 + r] = N[0 * 4 + r] * AB[c * 4 + 0] + N[1 * 4 + r] * AB[c * 4 + 1] + N[2 * 4 + r] * AB[c * 4 + 2] + N[3 * 4 + r] * AB[c * 4 + 3];
        std::memcpy(&Mskin[j], R, sizeof(R));
    }
}


static void DrawMeshWireCPU(HDC hdc, int W, int H, const std::vector<BindVertex>& v, const std::vector<uint32_t>& idx, const std::vector<ozz::math::Float4x4>& M, const Mat4& VP, COLORREF col = RGB(180, 180, 180)) {
    if (v.empty() || idx.empty()) return;
    std::vector<POINT> scr(v.size());
    std::vector<uint8_t> good(v.size(), 1);

    for (size_t i = 0; i < v.size(); ++i) {
        const auto& a = v[i];
        const uint16_t J[4] = { a.j0,a.j1,a.j2,a.j3 };
        const float    Wt[4] = { a.w0,a.w1,a.w2,a.w3 };

        float B[16] = { 0 };
        for (int k = 0; k < 4; ++k) {
            const float* Mj = (const float*)&M[J[k]];
            float w = Wt[k];
            for (int t = 0; t < 16; ++t) B[t] += w * Mj[t];
        }

        float X = B[0] * a.px + B[4] * a.py + B[8] * a.pz + B[12];
        float Y = B[1] * a.px + B[5] * a.py + B[9] * a.pz + B[13];
        float Z = B[2] * a.px + B[6] * a.py + B[10] * a.pz + B[14];
        float Ww = B[3] * a.px + B[7] * a.py + B[11] * a.pz + B[15];

        if (std::fabs(Ww) < 1e-6f) { good[i] = 0; continue; }
        X /= Ww; Y /= Ww; Z /= Ww;

        // project
        Vec3 ndc = TransformPoint(VP, { X,Y,Z });
        if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y) || !std::isfinite(ndc.z)) { good[i] = 0; continue; }
        if (std::fabs(ndc.x) > 2e4f || std::fabs(ndc.y) > 2e4f) { good[i] = 0; continue; } // guard

        scr[i] = ToScreen(ndc, W, H);
    }

    for (size_t t = 0, tri = 0; t + 2 < idx.size(); t += 3, ++tri) {
        if ((tri % g_wireStep) != 0) continue;
        uint32_t i0 = idx[t + 0], i1 = idx[t + 1], i2 = idx[t + 2];
        if (!good[i0] || !good[i1] || !good[i2]) continue;
        POINT a = scr[i0], b = scr[i1], c = scr[i2];
        DrawLine(hdc, a, b, col, 1); DrawLine(hdc, b, c, col, 1); DrawLine(hdc, c, a, col, 1);
    }
}
static void DrawWireMeshGPU(HDC hdc, int W, int H,
    const ozz::math::Float4x4* model,
    const ozz::animation::Skeleton& ozzSkel,
    const CpuModel& cpuModel,
    const Mat4& VP)
{
    if (!cpuModel.loaded) return;
    const int jointCount = cpuModel.jointCount;
    for (const auto& part : cpuModel.parts) {
        const auto& invBind = cpuModel.invBindGLB_slots[part.skinSlot];
        std::vector<ozz::math::Float4x4> Mskin;
        ComputeMskin(Mskin, model, invBind, part.nodeWorld, jointCount);
        DrawMeshWireCPU(hdc, W, H, part.verts, part.idx, Mskin, VP, RGB(200, 200, 255));
    }
}
static void RenderSkeleton(HDC hdc, int w, int h,
    const ozz::math::Float4x4* palette, int jointCount,
    ozz::span<const int16_t> parents, const Mat4& VP)
{
    if (!palette || jointCount <= 0) return;
    std::vector<POINT> Pts(jointCount);
    for (int j = 0; j < jointCount; ++j) { Vec3 t = ExtractTranslation(palette[j]); Pts[j] = ToScreen(TransformPoint(VP, t), w, h); }
    for (int j = 0; j < jointCount; ++j) { int16_t p = parents[j]; if (p >= 0) DrawLine(hdc, Pts[p], Pts[j], RGB(120, 220, 255), 2); }
    for (int j = 0; j < jointCount; ++j) DrawCircle(hdc, Pts[j], 3, RGB(255, 255, 255));
}
// ---------------- Main ----------------
int wmain(int argc, wchar_t** wargv) {
    InitDeterministicFP();
    std::filesystem::path folder = std::filesystem::current_path(); if (argc > 1) folder = wargv[1];
    if (char* envp = nullptr; true) { size_t L = 0; if (_dupenv_s(&envp, &L, "RF_ANIM_DIR") == 0 && envp && L > 0) { folder = envp; free(envp); } }

    auto skel = folder / "Animations/AnimationLibrary_Godot_Standard/skeleton.ozz";
    auto clipsDir = folder / "Animations/AnimationLibrary_Godot_Standard/clips";
    auto glbPath = folder / "Animations/AnimationLibrary_Godot_Standard/superhuman_man.glb";
    auto csvPath = folder / "remap.csv";

    std::unordered_map<std::string, std::string> csvMap; LoadRemapCSV(csvPath, csvMap);

    if (!std::filesystem::exists(skel)) { std::cerr << "Missing skeleton: " << skel.string() << "\n"; return 2; }
    if (!std::filesystem::exists(clipsDir)) { std::cerr << "Missing clips dir: " << clipsDir.string() << "\n"; return 3; }

    // enumerate clips
    std::vector<std::pair<std::string, std::string>> nameToFile;
    {
        std::vector<std::filesystem::path> files; for (auto& e : std::filesystem::directory_iterator(clipsDir))
            if (e.is_regular_file() && e.path().extension() == ".ozz") files.push_back(e.path());
        std::sort(files.begin(), files.end(), [](auto& a, auto& b) {return a.filename().string() < b.filename().string(); });
        const std::filesystem::path rel = "Animations/AnimationLibrary_Godot_Standard/clips";
        for (auto& p : files) nameToFile.emplace_back(p.stem().string(), (rel / p.filename()).string());
    }
    if (nameToFile.empty()) { std::cerr << "No .ozz clips found.\n"; return 5; }

    if (!g_app.pkg.load(folder.string(), nameToFile, "Animations/AnimationLibrary_Godot_Standard/skeleton.ozz")) { std::cerr << "RigPackage load failed.\n"; return 4; }

    std::cout << "[skeleton] joints=" << g_app.pkg.rig.numJoints() << "  soa_joints=" << g_app.pkg.rig.numSoaJoints() << "\n";
    for (size_t i = 0; i < g_app.pkg.bank.count(); ++i) {
        const auto* c = g_app.pkg.bank.getByIndex(i); const auto& nm = g_app.pkg.bank.names()[i];
        std::cout << "[clip] " << std::setw(28) << nm << " tracks=" << c->num_tracks() << " duration=" << std::fixed << std::setprecision(3) << c->duration() << "s"
            << "  match=" << (c->num_tracks() == g_app.pkg.rig.numJoints() ? "YES" : "NO") << "\n";
    }

    // determinism quick pass
    {
        const float dt = 1.f / 60.f; const int frames = 5 * 60; RF::Player det; int tested = 0;
        for (size_t i = 0; i < g_app.pkg.bank.count(); ++i) {
            const auto* clip = g_app.pkg.bank.getByIndex(i); const auto& nm = g_app.pkg.bank.names()[i];
            if (!clip || clip->num_tracks() != g_app.pkg.rig.numJoints() || clip->duration() <= 0.f) continue;
            if (!det.bind(&g_app.pkg.rig, clip)) { std::cout << "[skip-bind] " << nm << "\n"; continue; }
            uint64_t h1 = RunClip(det, dt, frames); det.bind(&g_app.pkg.rig, clip); uint64_t h2 = RunClip(det, dt, frames); PrintResult(nm, h1, h2); ++tested;
        }
        if (tested == 0) std::cerr << "No compatible clips for determinism pass.\n";
    }

    // bind-pose palette + hips index
    BuildOzzBindWorld(g_app.pkg.rig.skeleton, g_ozzBindWorld);
    { auto names = g_app.pkg.rig.skeleton.joint_names(); for (int i = 0; i < g_app.pkg.rig.numJoints(); ++i) { auto c = Canon(names[i]); if (c == "hips" || c == "pelvis") { g_hipsIndex = i; break; } } }

    // clips list and bind
    g_app.clips.clear(); for (size_t i = 0; i < g_app.pkg.bank.count(); ++i) { const auto* c = g_app.pkg.bank.getByIndex(i); if (c && c->num_tracks() == g_app.pkg.rig.numJoints()) g_app.clips.push_back(g_app.pkg.bank.names()[i]); }
    if (g_app.clips.empty()) { std::cerr << "No bindable clips.\n"; return 6; }
    g_app.ci = 0; g_app.player.bind(&g_app.pkg.rig, g_app.pkg.bank.get(g_app.clips[g_app.ci])); g_app.player.setLoop(true);

    // load GLB model (multi-node)
    CpuModel model; if (std::filesystem::exists(glbPath)) {
        if (!LoadGLBToCpuModel(glbPath, g_app.pkg.rig.skeleton, csvMap, model)) { std::cout << "[info] GLB load failed; skeleton only.\n"; }
        else {
            // build OZZ inv-binds (inverse of bind-world)
            model.invBindOZZ.assign(model.jointCount, ozz::math::Float4x4::identity());
            for (int j = 0; j < model.jointCount; ++j) {
                float M[16], Inv[16]; std::memcpy(M, &g_ozzBindWorld[j], sizeof(M));
                double inv[16], a[16]; for (int i = 0; i < 16; ++i) a[i] = M[i];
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
                inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
                inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
                double det = (double)M[0] * inv[0] + (double)M[1] * inv[4] + (double)M[2] * inv[8] + (double)M[3] * inv[12];
                if (std::fabs(det) < 1e-12) { for (int i = 0; i < 16; ++i) Inv[i] = (i % 5 == 0) ? 1.f : 0.f; }
                else { det = 1.0 / det; for (int i = 0; i < 16; ++i) Inv[i] = (float)(inv[i] * det); }
                model.invBindOZZ[j] = MatFrom(Inv);
            }
        }
    }
    else { std::cout << "[info] No GLB at " << glbPath.string() << "\n"; }

    g_app.hwnd = CreateSimpleWindow(g_app.width, g_app.height); if (!g_app.hwnd) { std::cerr << "CreateWindow failed.\n"; return 7; }
    bgfx::Init init{};
    init.platformData.nwh = g_app.hwnd;
    ShowWindow(g_app.hwnd, SW_SHOW);
    SetForegroundWindow(g_app.hwnd);   // bring app to foreground
    SetActiveWindow(g_app.hwnd);       // make it the active window
    SetFocus(g_app.hwnd);              // and give it keyboard focus

    BBResize(g_app.hwnd, g_app.width, g_app.height);

    const float dt = 1.f / 60.f; auto next = std::chrono::high_resolution_clock::now();
    while (g_app.running) {
        MSG msg; while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        auto now = std::chrono::high_resolution_clock::now(); if (now < next) { Sleep(1); continue; }
        next += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(dt));

        if (!g_app.paused) { g_app.player.setSpeed(g_app.speed); g_app.player.tick(dt); }

        // --- CAMERA UPDATE (inside the main while-loop, before V/P/VP) ---
        {
            if (g_freeCam) {
                static auto t0 = std::chrono::high_resolution_clock::now();
                auto  t1 = std::chrono::high_resolution_clock::now();
                float dtMove = std::chrono::duration<float>(t1 - t0).count();
                t0 = t1;

                float speed = g_moveSpeed;
                if (kd(VK_SHIFT))   speed *= 2.0f;
                if (kd(VK_CONTROL)) speed *= 0.5f;

                float cy = std::cos(g_yaw), sy = std::sin(g_yaw);
                float cp = std::cos(g_pitch), sp = std::sin(g_pitch);
                Vec3 fwd{ sy * cp,  sp,   -cy * cp };
                Vec3 right{ cy,    0.0f,  sy };

                if (kd('W') || kd(VK_UP)) { g_camPos.x += fwd.x * speed * dtMove;  g_camPos.y += fwd.y * speed * dtMove;  g_camPos.z += fwd.z * speed * dtMove; }
                if (kd('S') || kd(VK_DOWN)) { g_camPos.x -= fwd.x * speed * dtMove;  g_camPos.y -= fwd.y * speed * dtMove;  g_camPos.z -= fwd.z * speed * dtMove; }
                if (kd('D') || kd(VK_RIGHT)) { g_camPos.x += right.x * speed * dtMove; g_camPos.y += right.y * speed * dtMove; g_camPos.z += right.z * speed * dtMove; }
                if (kd('A') || kd(VK_LEFT)) { g_camPos.x -= right.x * speed * dtMove; g_camPos.y -= right.y * speed * dtMove; g_camPos.z -= right.z * speed * dtMove; }
                if (kd('E') || kd(VK_PRIOR)) { g_camPos.y += speed * dtMove; } // PgUp
                if (kd('Q') || kd(VK_NEXT)) { g_camPos.y -= speed * dtMove; } // PgDn

                g_app.camEye = g_camPos;
                g_app.camAt = { g_camPos.x + fwd.x, g_camPos.y + fwd.y, g_camPos.z + fwd.z };

            }

            else {
                // fallback: chase (hips) — your old code, left intact
                const ozz::math::Float4x4* pal = g_bindPreview ? g_ozzBindWorld.data()
                    : g_app.player.palette();
                if (pal) {
                    Vec3 hips = ExtractTranslation(pal[g_hipsIndex]);
                    Vec3 targetAt = { hips.x, hips.y + 0.9f, hips.z };
                    Vec3 targetEye = { targetAt.x, targetAt.y + g_camHeightOff, targetAt.z + g_camDist };
                    auto lerp = [](float a, float b, float t) {return a + (b - a) * t; }; const float k = 0.15f;
                    g_app.camAt.x = lerp(g_app.camAt.x, targetAt.x, k);
                    g_app.camAt.y = lerp(g_app.camAt.y, targetAt.y, k);
                    g_app.camAt.z = lerp(g_app.camAt.z, targetAt.z, k);
                    g_app.camEye.x = lerp(g_app.camEye.x, targetEye.x, k);
                    g_app.camEye.y = lerp(g_app.camEye.y, targetEye.y, k);
                    g_app.camEye.z = lerp(g_app.camEye.z, targetEye.z, k);
                }
            }
        }



        const float aspect = float(g_app.width) / float(std::max(1, g_app.height));
        Mat4 V = LookAt(g_app.camEye, g_app.camAt, g_app.camUp);
        Mat4 P = Perspective(g_fovDeg, aspect, 0.05f, 500.0);  // <-- this goes here
        Mat4 VP = Mul(P, V);

        if (g_bb.dc == nullptr || g_bb.w != g_app.width || g_bb.h != g_app.height) BBResize(g_app.hwnd, g_app.width, g_app.height);
        Clear(g_bb.dc, RGB(16, 18, 24), g_app.width, g_app.height);

        {
            if ((g_titleTick++ & 7) == 0) {
                char buf[256];
                bool fg = (GetForegroundWindow() == g_app.hwnd);
                std::snprintf(buf, sizeof(buf),
                    "Clip:%s  t=%.2f/%.2f  Mesh:%s  Skel:%s  Inv:%s  Free:%s  Node:%s  step:%d  FoV:%.0f  FG:%s",
                    g_app.clips[g_app.ci].c_str(),
                    g_app.player.time(), g_app.player.duration(),
                    g_showMesh ? "ON" : "OFF", g_showSkeleton ? "ON" : "OFF",
                    g_useOzzInv ? "OZZ" : "GLB", g_freeCam ? "ON" : "OFF",
                    g_ignoreNode ? "OFF" : "ON", g_wireStep, g_fovDeg,
                    fg ? "Y" : "N");
                SetWindowTextA(g_app.hwnd, buf);
            }

        }

        const ozz::math::Float4x4* palette = g_bindPreview ? g_ozzBindWorld.data() : g_app.player.palette();

        // draw aggregated model
        if (model.loaded && g_showMesh && palette) {
            std::vector<ozz::math::Float4x4> mskin;
            for (const auto& part : model.parts) {
                const auto& invB = g_useOzzInv ? model.invBindOZZ
                    : model.invBindGLB_slots[part.skinSlot];

                const ozz::math::Float4x4& nodeM = g_ignoreNode
                    ? ozz::math::Float4x4::identity()
                    : part.nodeWorld;

                ComputeMskin(mskin, palette, invB, nodeM, model.jointCount);

                // triangle skipping (perf)
                if (g_wireStep > 1) {
                    // lightweight skip inside DrawMeshWireCPU: see next snippet
                }
				//DrawWireMeshGPU(g_bb.dc, g_app.width, g_app.height, palette, g_app.pkg.rig.skeleton, model, VP);
                DrawMeshWireCPU(g_bb.dc, g_app.width, g_app.height, part.verts, part.idx, mskin, VP, RGB(180, 180, 180));
                
            }
        }


        if (g_showSkeleton) {
            RenderSkeleton(g_bb.dc, g_app.width, g_app.height, palette ? palette : g_app.player.palette(), g_app.pkg.rig.numJoints(), g_app.pkg.rig.jointParents(), VP);
        }

        HDC hdc = GetDC(g_app.hwnd); BitBlt(hdc, 0, 0, g_app.width, g_app.height, g_bb.dc, 0, 0, SRCCOPY); ReleaseDC(g_app.hwnd, hdc);
    }
    return 0;
}
