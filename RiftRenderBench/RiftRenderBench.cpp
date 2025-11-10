// RiftRenderBench_dx11.cpp — RR + OZZ (Skinned, GPU, Column-Major) on Direct3D 11
// Hotkeys: Space play/pause, ←/→ step, +/- speed
//          F1 unlit, F2 identity palette toggle (kept for parity), F3 flip winding, F4 identity Gm
//          F6 albedo, F8 print diag, F9 mode (pinned to Skinned here)
//          H free/orbit, K anchor (Bounds/Mesh/Hips), R reset look, [ / ] orbit distance, Esc quit
//
// Build: /std:c++20 /O2 /MT
// Link : d3d11.lib; d3dcompiler.lib; dxgi.lib; User32.lib; Gdi32.lib; Ole32.lib; windowscodecs.lib
//        RiftRenderer.lib; ozz_animation.lib; ozz_base.lib
//
// Notes:
// - All math and uploads for bones/CBs are COLUMN-MAJOR.
// - External shaders are loaded from: .\data\shaders\hlsl\RRF_StandardVS.cso and RRF_StandardPS.cso
//   with #pragma pack_matrix(column_major) and matrix-on-left multiplies.
// - Bone palette on GPU:  S[j] = BaseWorld * OZZ_World[j] * InvBindGLB_OZZ[j]  (CM).
// - No corrLocal or worldGLTF_like rebuild; this matches your CPU bench exactly.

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
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <nlohmann/json.hpp>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")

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
#include <DirectXMath.h>
namespace dx = DirectX;
using dx::XMFLOAT2; using dx::XMFLOAT3; using dx::XMFLOAT4; using dx::XMFLOAT4X4;

#include "include/RiftAnimations/RiftAnimations.hpp"
#include "../../include/RiftRenderer/rr_types.hpp"
#include "../../include/RiftRenderer/rr_gltf.hpp"

// -------- Materials / textures plumbing --------
struct MaterialCPU {
    float baseColor[4];      // linear
    float emissive[4];       // rgb, a = intensity
    float absorption[4];     // 1/m
    float metallic = 0, roughness = 1, transmission = 0, thickness = 1, ior = 1.5f, sss = 0;
    float clearcoat = 0, clearcoatRough = 0, anisotropy = 0;
    uint32_t flags = 0;
    float rimPower = 2.0f, rimGain = 1.0f;
};

static inline uint32_t FlagsMaskFromJson(const nlohmann::json& jMeta, const nlohmann::json& arr) {
    uint32_t m = 0;
    if (!jMeta.contains("flag_bits") || !arr.is_array()) return 0;
    const auto& fb = jMeta["flag_bits"];
    for (auto& s : arr) {
        if (!s.is_string()) continue;
        auto it = fb.find(s.get<std::string>());
        if (it != fb.end() && it->is_number_integer()) m |= (uint32_t)it->get<int>();
    }
    return m;
}
static inline float srgbToLinear(float c) {
    // sRGB [0..1] → linear
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
static inline void HexSRGBtoLinearRGBA(const std::string& hex, float out[4], float alpha = 1.0f) {
    // "#RRGGBB"
    auto h = hex; if (!h.empty() && h[0] == '#') h.erase(h.begin());
    unsigned v = 0; if (h.size() >= 6) { std::stringstream ss; ss << std::hex << h.substr(0, 6); ss >> v; }
    float r = ((v >> 16) & 0xFF) / 255.f, g = ((v >> 8) & 0xFF) / 255.f, b = (v & 0xFF) / 255.f;
    out[0] = srgbToLinear(r); out[1] = srgbToLinear(g); out[2] = srgbToLinear(b); out[3] = alpha;
}
static bool g_faceFlipY = false;

// Simple WIC PNG/JPG → SRV
// Simple WIC PNG/JPG → SRV  (no C2362; no "bypass init")
static ID3D11ShaderResourceView* LoadSRV_WIC(ID3D11Device* dev, const std::wstring& file)
{
    IWICImagingFactory* f = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cvt = nullptr;
    ID3D11ShaderResourceView* out = nullptr;

    std::vector<uint8_t> rgba; // declared before any control transfers

    do {
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
        if (FAILED(hr)) break;

        hr = f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, &dec);
        if (FAILED(hr)) break;

        hr = dec->GetFrame(0, &fr);
        if (FAILED(hr)) break;

        hr = f->CreateFormatConverter(&cvt);
        if (FAILED(hr)) break;

        hr = cvt->Initialize(fr, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) break;

        UINT w = 0, h = 0;
        fr->GetSize(&w, &h);
        if (!w || !h) break;

        rgba.resize((size_t)w * h * 4);
        hr = cvt->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data());
        if (FAILED(hr)) break;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = w; td.Height = h;
        td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.Usage = D3D11_USAGE_IMMUTABLE;

        D3D11_SUBRESOURCE_DATA srd{ rgba.data(), w * 4, 0 };

        ID3D11Texture2D* tex = nullptr;
        hr = dev->CreateTexture2D(&td, &srd, &tex);
        if (FAILED(hr)) break;

        dev->CreateShaderResourceView(tex, nullptr, &out);
        tex->Release();

    } while (false);

    if (cvt) cvt->Release();
    if (fr)  fr->Release();
    if (dec) dec->Release();
    if (f)   f->Release();
    return out;
}


static bool LoadMaterialsV1(const std::wstring& path, std::unordered_map<std::string, MaterialCPU>& out) {
    out.clear();
    FILE* f = nullptr; _wfopen_s(&f, path.c_str(), L"rb"); if (!f) return false;
    std::string s; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, buf + n);
    fclose(f);
    nlohmann::json j = nlohmann::json::parse(s, nullptr, false);
    if (j.is_discarded() || !j.contains("materials")) return false;
    const auto& meta = j.contains("meta") ? j["meta"] : nlohmann::json::object();
    for (auto& m : j["materials"]) {
        if (!m.contains("id")) continue;
        MaterialCPU M{};
        // base color (sRGB hex) → linear
        if (m.contains("baseColor_srgb")) HexSRGBtoLinearRGBA(m["baseColor_srgb"].get<std::string>(), M.baseColor, 1.0f);
        // emissive color hex + intensity in "emissive_intensity"
        float emiRGBA[4]{ 1,1,1,0 };
        if (m.contains("emissive_color")) HexSRGBtoLinearRGBA(m["emissive_color"].get<std::string>(), emiRGBA, 1.0f);
        M.emissive[0] = emiRGBA[0]; M.emissive[1] = emiRGBA[1]; M.emissive[2] = emiRGBA[2];
        M.emissive[3] = m.value("emissive_intensity", 0.0f);
        // floats
        M.metallic = m.value("metallic", 0.0f);
        M.roughness = m.value("roughness", 1.0f);
        M.transmission = m.value("transmission", 0.0f);
        M.thickness = m.value("thickness_mm", 1.0f);
        M.ior = m.value("ior", 1.5f);
        M.sss = m.value("sss", 0.0f);
        M.clearcoat = m.value("clearcoat", 0.0f);
        M.clearcoatRough = m.value("clearcoatRough", 0.0f);
        M.anisotropy = m.value("anisotropy", 0.0f);
        M.rimPower = m.value("rim_power", 2.0f);
        M.rimGain = m.value("rim_gain", 1.0f);
        // absorption array
        if (m.contains("absorption") && m["absorption"].is_array() && m["absorption"].size() >= 3) {
            M.absorption[0] = m["absorption"][0].get<float>();
            M.absorption[1] = m["absorption"][1].get<float>();
            M.absorption[2] = m["absorption"][2].get<float>();
            M.absorption[3] = 0.0f;
        }
        else { M.absorption[0] = M.absorption[1] = M.absorption[2] = 0.0f; M.absorption[3] = 0.0f; }
        // flags
        M.flags = FlagsMaskFromJson(meta, m.value("flags", nlohmann::json::array()));
        out.emplace(m["id"].get<std::string>(), M);
    }
    return true;
}
struct TexSet {
    ID3D11ShaderResourceView* base = nullptr; // t0
    ID3D11ShaderResourceView* norm = nullptr; // t1
    ID3D11ShaderResourceView* rma = nullptr; // t2 (we’ll synthesize from roughness if needed)
};

static TexSet LoadTexSet_SuperhumanMan(ID3D11Device* dev, const std::wstring& exeRoot) {
    TexSet ts{};
    auto P = [&](const wchar_t* rel)->std::wstring { return exeRoot + L"\\data\\textures\\superhuman_man\\" + rel; };

    
    // Pick “Light” or “Dark” as your base color
    std::wstring albedo = P(L"T_Superhero_Male_Ligh.png"); // or T_Superhero_Male_Dark.png
    std::wstring texture = P(L"T_Superhero_Male_Normal.png");
    std::wstring roughness = P(L"T_Superhero_Male_Roughness.png");

    ts.base = LoadSRV_WIC(dev, albedo);
    wprintf(L"Loaded albedo texture: %s\n", albedo.c_str());
    ts.norm = LoadSRV_WIC(dev, texture);
    wprintf(L"Loaded normal texture: %s\n", texture.c_str());

    // Build a single-channel roughness atlas into RGB (R=rough, G=metal, B=AO=1)
    if (ID3D11ShaderResourceView* roughSRV = LoadSRV_WIC(dev, roughness)) {
		wprintf(L"Loaded roughness texture: %s\n", roughness.c_str());
        // read back roughness and pack to immutable RGB (rough, metal=0, ao=1)
        ID3D11Resource* rsrc = nullptr; roughSRV->GetResource(&rsrc);
        ID3D11Texture2D* t2 = nullptr; if (rsrc) rsrc->QueryInterface(IID_PPV_ARGS(&t2));
        D3D11_TEXTURE2D_DESC td{}; if (t2) t2->GetDesc(&td);
        // make a new GPU texture with same dims (we won’t CPU-read the original; just reuse it as-is).
        // Simple choice: just bind the roughness texture itself to t2 and default metal/ao in shader if tRMA==null.
        // But if you want packed RMA now, you’d need to stage & map — skipping for brevity:
        ts.rma = roughSRV; // bind rough to t2 and handle metal/ao defaults in shader
        if (t2) t2->Release();
        if (rsrc) rsrc->Release();
    }
    return ts;
}

// ---------- tiny file helper (for external CSOs) ----------
static bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out) {
    FILE* f = nullptr; _wfopen_s(&f, path.c_str(), L"rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return false; }
    out.resize((size_t)n);
    fread(out.data(), 1, (size_t)n, f);
    fclose(f);
    return true;
}

// ---------- optional remap.json loader ----------
static bool LoadRemapJSON(const wchar_t* path, std::vector<int>& out) {
    out.clear();
    FILE* f = nullptr; _wfopen_s(&f, path, L"rb"); if (!f) return false;
    std::string s; char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0; ) s.append(buf, buf + n);
    fclose(f);
    const char* p = s.c_str(); const char* e = p + s.size();
    while (p < e && *p != '[') ++p; if (p == e) return false; ++p;
    auto skipws = [&] { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',')) ++p; };
    while (true) {
        skipws(); if (p >= e || *p == ']') break;
        bool neg = false; if (*p == '-') { neg = true; ++p; }
        int v = 0; bool any = false;
        while (p < e && *p >= '0' && *p <= '9') { any = true; v = v * 10 + (*p - '0'); ++p; }
        if (!any) break; out.push_back(neg ? -v : v);
        while (p < e && *p != ',' && *p != ']') ++p; if (p < e && *p == ',') ++p;
    }
    return !out.empty();
}
// Camera Helpers
static inline float Deg2Rad(float d) { return d * 3.14159265358979323846f / 180.0f; }

static float FitOrbitDistForSphere(float radius, float fovY_deg, float aspect, float margin = 1.15f)
{
    float fovy = Deg2Rad(fovY_deg);
    float fovx = 2.0f * std::atan(std::tan(fovy * 0.5f) * aspect);
    float needY = radius / std::tan(fovy * 0.5f);
    float needX = radius / std::tan(fovx * 0.5f);
    return margin * std::max(needX, needY);
}

// ---------- column-major helpers ----------
static const std::array<float, 16> kI4{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

static inline std::array<float, 16> mul_col(const std::array<float, 16>& A, const std::array<float, 16>& B) {
    std::array<float, 16> R{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            R[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3];
    return R;
}

// ---------- camera/input ----------
struct Cam {
    // Free-fly state
    dx::XMFLOAT3 pos{ 0,1.6f,6.0f };
    dx::XMFLOAT3 at{ 0.0f,1.4f,0.0f };
    int   anchorMode = 0; // 0=Bounds, 1=Mesh node, 2=Hips
    dx::XMFLOAT3 anchorCached{ 0,1,0 };

    float yaw = 0.f, pitch = 0.f, roll = 0.f;   // radians
    float fovDeg = 65.f, moveSpeed = 4.f;

    // Orbit state
    dx::XMFLOAT3 target{ 0,1.0f,0 };
    float orbitAz = 0.f;     // radians (wraps freely)
    float orbitEl = -0.10f;  // [-pi/2+ε, +pi/2-ε]
    float orbitDist = 6.f;

    // Mode & input
    bool  free = true;           // H toggles free/orbit
    bool  mouseLook = false;
    bool  altOrbit = false;      // Alt forces orbit while held (Maya-style)
    bool  mmbPan = false;        // middle-mouse panning
    POINT lastMouse{ 0,0 };
};
static Cam g_cam;

static unsigned char g_key[256]{};
static inline bool kd(int vk) { return g_key[vk] != 0; }
static int g_winW = 1280, g_winH = 720;
static int g_hipsIndex = -1;
static std::vector<std::string> g_clipNames;
static int g_clipIdx = -1;
// ---- Globals so WndProc can switch clips ----
static RF::RigPackage* g_pkg = nullptr;
static RF::Player* g_play = nullptr;

static void BindClip(RF::RigPackage& pkg, RF::Player& player, int idx) {
    if (idx < 0 || idx >= (int)g_clipNames.size()) return;
    const char* name = g_clipNames[(size_t)idx].c_str();
    const ozz::animation::Animation* c = pkg.bank.get(name);
    if (c && player.bind(&pkg.rig, c)) {
        player.seekNormalized(0.0f);
        g_clipIdx = idx;
        wprintf(L"[diag] clip=\"%hs\" tracks=%d dur=%.3fs\n", name, c->num_tracks(), c->duration());
    }
    else {
        wprintf(L"[diag] bind failed for \"%hs\"\n", name);
    }
}

#include <xmmintrin.h>
#include <pmmintrin.h>
#include <cfenv>
static void InitDeterministicFP() {
    std::fesetround(FE_TONEAREST); std::feclearexcept(FE_ALL_EXCEPT);
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    unsigned mx = _mm_getcsr(); mx |= (1u << 15) | (1u << 6); _mm_setcsr(mx);
}

// ---------- skin usage histogram ----------
static void BuildUsedByJoint(const uint8_t* srcVB,
    uint32_t      stride,
    size_t        vcount,
    int           glbJointCount,
    std::vector<uint32_t>& used)
{
    used.assign((size_t)glbJointCount, 0);

    if (!srcVB || stride < 64) return; // our interleave is 64 bytes: pos/nrm/uv + u32x4 + f32x4

    for (size_t i = 0; i < vcount; ++i)
    {
        const uint8_t* s = srcVB + i * (size_t)stride;

        // joints: u32x4 at +32
        const uint32_t* j = reinterpret_cast<const uint32_t*>(s + 32);
        // weights: float4 at +48
        const float* w = reinterpret_cast<const float*>(s + 48);

        // Count each joint that has a positive weight
        if (j[0] < (uint32_t)glbJointCount && w[0] > 0.0f) ++used[j[0]];
        if (j[1] < (uint32_t)glbJointCount && w[1] > 0.0f) ++used[j[1]];
        if (j[2] < (uint32_t)glbJointCount && w[2] > 0.0f) ++used[j[2]];
        if (j[3] < (uint32_t)glbJointCount && w[3] > 0.0f) ++used[j[3]];
    }
}

static void HardMapUnmappedToAncestor(std::vector<int>& gltfToOzz, const std::vector<int>& skinParent, int hipsOzz) {
    const int glbJ = (int)gltfToOzz.size();
    int inherited = 0, hipfills = 0;
    for (int gj = 0; gj < glbJ; ++gj) {
        if (gltfToOzz[gj] >= 0) continue;
        int a = (gj >= 0 && (size_t)gj < skinParent.size()) ? skinParent[(size_t)gj] : -1;
        while (a >= 0 && gltfToOzz[a] < 0) a = skinParent[(size_t)a];
        if (a >= 0) { gltfToOzz[gj] = gltfToOzz[a]; ++inherited; }
        else { gltfToOzz[gj] = std::max(0, hipsOzz); ++hipfills; }
    }
    printf("[remap] hardmap: inherited=%d  hips=%d  (glbJ=%d)\n", inherited, hipfills, glbJ);
}

// ---------- mesh world ----------
static std::array<float, 16> ComputeMeshWorld(const rr::GLTFScene& rig, const rr::Pose& rigBindPose, bool identityGm) {
    if (identityGm || rig.skin.joints.empty()) return kI4;
    int rootJoint = rig.skin.joints[0];
    int meshNode = (rootJoint >= 0 && (size_t)rootJoint < rig.skin.nodeParent.size()) ? rig.skin.nodeParent[(size_t)rootJoint] : -1;
    if (meshNode >= 0 && (size_t)meshNode < rigBindPose.global.size())
        return rigBindPose.global[(size_t)meshNode];
    return kI4;
}
// --- Replace old ComputeMeshWorld with this ---
static std::array<float, 16> ComputeMeshWorld_NoReflect(
    const rr::GLTFScene& rig,
    const rr::Pose& rigBindPose,
    bool identityGm,
    bool* outReflected = nullptr)
{
    if (outReflected) *outReflected = false;
    if (identityGm || rig.skin.joints.empty()) return kI4;

    int rootJoint = rig.skin.joints[0];
    int meshNode = (rootJoint >= 0 && (size_t)rootJoint < rig.skin.nodeParent.size())
        ? rig.skin.nodeParent[(size_t)rootJoint] : -1;
    if (meshNode < 0 || (size_t)meshNode >= rigBindPose.global.size())
        return kI4;

    // Copy the GLTF mesh node world
    std::array<float, 16> M = rigBindPose.global[(size_t)meshNode];

    // Compute 3x3 determinant to detect reflections (column-major)
    const float* a = M.data();
    float m00 = a[0], m01 = a[4], m02 = a[8];
    float m10 = a[1], m11 = a[5], m12 = a[9];
    float m20 = a[2], m21 = a[6], m22 = a[10];
    float det = m00 * (m11 * m22 - m12 * m21)
        - m01 * (m10 * m22 - m12 * m20)
        + m02 * (m10 * m21 - m11 * m20);

    if (det < 0.0f) {
        // Flip X to remove the reflection (column-major: first column is X basis)
        M[0] = -M[0];   M[1] = -M[1];   M[2] = -M[2];
        if (outReflected) *outReflected = true;
    }
    return M;
}

// ---------- camera ----------
static dx::XMMATRIX BuildViewFromCamera(const Cam& cam) {
    using namespace DirectX;
    XMVECTOR eye = XMVectorSet(cam.pos.x, cam.pos.y, cam.pos.z, 1);
    XMVECTOR at = XMVectorSet(cam.at.x, cam.at.y, cam.at.z, 1);
    XMVECTOR up = XMVectorSet(0, 1, 0, 0);           // normalized up

    // Guard: if forward ~ up, build an orthonormal up from right×forward
    XMVECTOR fwd = XMVector3Normalize(XMVectorSubtract(at, eye));
    float cosUp = XMVectorGetX(XMVector3Dot(fwd, up));
    if (fabsf(cosUp) > 0.98f) {
        XMVECTOR right = XMVector3Normalize(XMVector3Cross(fwd, XMVectorSet(0, 0, 1, 0)));
        if (XMVector3Equal(right, XMVectorZero())) right = XMVectorSet(1, 0, 0, 0);
        up = XMVector3Normalize(XMVector3Cross(right, fwd));
    }
    return XMMatrixLookAtLH(eye, at, up);
}


static void UpdateCamera(float dt,
    const std::array<float, 16>& meshWorld,
    const ozz::math::Float4x4* pal, int palCount,
    const dx::XMFLOAT3& boundsCenter)
{
    // Select anchor/target
    dx::XMFLOAT3 anchor = boundsCenter;
    if (g_cam.anchorMode == 1) { anchor = { meshWorld[12], meshWorld[13], meshWorld[14] }; }
    else if (g_cam.anchorMode == 2 && pal && g_hipsIndex >= 0 && g_hipsIndex < palCount) {
        const float* M = (const float*)&pal[g_hipsIndex]; anchor = { M[12], M[13], M[14] };
    }
    g_cam.anchorCached = anchor;
    g_cam.target = anchor;

    // FREE-FLY: WASD/EQ with yaw/pitch
    if (g_cam.free && !g_cam.altOrbit) {
        float speed = g_cam.moveSpeed * (kd(VK_SHIFT) ? 2.f : 1.f) * (kd(VK_CONTROL) ? 0.5f : 1.f);
        float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
        float cp = std::cos(g_cam.pitch), sp = std::sin(g_cam.pitch);
        dx::XMFLOAT3 fwd{ sy * cp, sp, -cy * cp }, right{ cy, 0.f, sy };
        if (kd('W') || kd(VK_UP)) { g_cam.pos.x += fwd.x * speed * dt; g_cam.pos.y += fwd.y * speed * dt; g_cam.pos.z += fwd.z * speed * dt; }
        if (kd('S') || kd(VK_DOWN)) { g_cam.pos.x -= fwd.x * speed * dt; g_cam.pos.y -= fwd.y * speed * dt; g_cam.pos.z -= fwd.z * speed * dt; }
        if (kd('D') || kd(VK_RIGHT)) { g_cam.pos.x += right.x * speed * dt; g_cam.pos.z += right.z * speed * dt; }
        if (kd('A') || kd(VK_LEFT)) { g_cam.pos.x -= right.x * speed * dt; g_cam.pos.z -= right.z * speed * dt; }
        if (kd('E') || kd(VK_PRIOR)) { g_cam.pos.y += speed * dt; }
        if (kd('Q') || kd(VK_NEXT)) { g_cam.pos.y -= speed * dt; }
        g_cam.at = { g_cam.pos.x + fwd.x, g_cam.pos.y + fwd.y, g_cam.pos.z + fwd.z };
    }
    else {
        // ORBIT: azimuth/elevation/distance around target (full 360° azimuth)
        float ca = std::cos(g_cam.orbitAz), sa = std::sin(g_cam.orbitAz);
        float ce = std::cos(g_cam.orbitEl), se = std::sin(g_cam.orbitEl);
        dx::XMFLOAT3 offset{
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


// ---------- misc ----------
static std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH]; DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n == MAX_PATH) return L".";
    std::wstring p(buf, buf + n); size_t slash = p.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : p.substr(0, slash);
}
static void ensure_console() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    FILE* f = nullptr; freopen_s(&f, "CONOUT$", "w", stdout); freopen_s(&f, "CONOUT$", "w", stderr);
}

// ---------- DX11 ----------
template<typename T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct DX11 {
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr; IDXGISwapChain* sc = nullptr;
    ID3D11RenderTargetView* rtv = nullptr; ID3D11Texture2D* ds = nullptr; ID3D11DepthStencilView* dsv = nullptr;
    ID3D11RasterizerState* rs_cullCW = nullptr; ID3D11RasterizerState* rs_flip = nullptr; int W = 0, H = 0;

    bool init(HWND hwnd, int w, int h) {
        W = w; H = h;
        DXGI_SWAP_CHAIN_DESC sd{}; sd.BufferCount = 2; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferDesc = { (UINT)w,(UINT)h, {0,1}, DXGI_FORMAT_R8G8B8A8_UNORM };
        sd.SampleDesc = { 1,0 }; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        UINT flags = 0; D3D_FEATURE_LEVEL fl{};
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
            D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx))) return false;
        return resize(w, h);
    }
    bool resize(int w, int h) {
        if (!dev || !ctx || !sc) return false; W = w; H = h;
        SafeRelease(rtv); SafeRelease(ds); SafeRelease(dsv);
        if (FAILED(sc->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0))) return false;
        ID3D11Texture2D* back = nullptr; if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back))) return false;
        dev->CreateRenderTargetView(back, nullptr, &rtv); SafeRelease(back);
        D3D11_TEXTURE2D_DESC td{}; td.Width = (UINT)w; td.Height = (UINT)h; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &ds))) return false;
        if (FAILED(dev->CreateDepthStencilView(ds, nullptr, &dsv))) return false;
        SafeRelease(rs_cullCW); SafeRelease(rs_flip);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_BACK;
        rd.DepthClipEnable = TRUE;

        // CCW is front (standard)
        rd.FrontCounterClockwise = TRUE;
        dev->CreateRasterizerState(&rd, &rs_cullCW);

        // Flipped front (use with reflected ^ flipW)
        rd.FrontCounterClockwise = FALSE;
        dev->CreateRasterizerState(&rd, &rs_flip);

        return true;
    }
    void beginFrame(float rgba[4]) {
        ctx->OMSetRenderTargets(1, &rtv, dsv);
        ctx->ClearRenderTargetView(rtv, rgba);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        D3D11_VIEWPORT vp{ 0.f,0.f,(float)W,(float)H,0.f,1.f }; ctx->RSSetViewports(1, &vp);
    }
    void present() { sc->Present(1, 0); }
    ~DX11() { SafeRelease(rs_cullCW); SafeRelease(rs_flip); SafeRelease(dsv); SafeRelease(ds); SafeRelease(rtv); SafeRelease(sc); SafeRelease(ctx); SafeRelease(dev); }
};

// ---------- shaders ----------
static const char* gUnifiedHLSL = R"(
#pragma pack_matrix(column_major)
cbuffer CBFrame : register(b0){
    float4x4 u_viewProj;
    float4x4 u_model;
    float4   u_mat0;
    float4   u_mat1;
    float4   u_debug; // x: 1=Rigid, 2=Skinned
}
StructuredBuffer<float4x4> u_bones : register(t0);
Texture2D tex0  : register(t1);
SamplerState samp0 : register(s0);

struct VSIn{
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv  : TEXCOORD0;
    uint4  ji  : BLENDINDICES0;
    float4 wt  : BLENDWEIGHT0;
};
struct VSOut{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
    float3 nrm : TEXCOORD1;
};

VSOut VSMain(VSIn i){
    VSOut o;
    uint j0=i.ji.x, j1=i.ji.y, j2=i.ji.z, j3=i.ji.w;
    float4 w = i.wt;
    bool rigid = abs(u_debug.x - 1.0) < 0.5;
    if (rigid) { w=float4(1,0,0,0); j1=j2=j3=j0; }

    float4 v  = float4(i.pos,1);
    float3 vn = i.nrm;

    float4x4 m0=u_bones[j0], m1=u_bones[j1], m2=u_bones[j2], m3=u_bones[j3];

    float4 p = mul(m0,v)*w.x + mul(m1,v)*w.y + mul(m2,v)*w.z + mul(m3,v)*w.w;
    float3 n = normalize( mul((float3x3)m0,vn)*w.x + mul((float3x3)m1,vn)*w.y
                        + mul((float3x3)m2,vn)*w.z + mul((float3x3)m3,vn)*w.w );

    o.pos = mul(u_viewProj, p);
    o.uv  = i.uv;
    o.nrm = n;
    return o;
}

float4 PSMain(VSOut I) : SV_Target{
    float3 base = u_mat0.rgb;
    float hasAlb = u_mat1.x;
    float unlit  = u_mat1.y;
    if (hasAlb > 0.5) base *= tex0.Sample(samp0, I.uv).rgb;
    if (unlit > 0.5) return float4(base,1);
    float3 L = normalize(float3(-0.3,0.8,0.5));
    float diff = saturate(dot(I.nrm,L))*0.85 + 0.15;
    return float4(base*diff,1);
}
)";

struct Shaders {
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11InputLayout* il = nullptr; ID3D11SamplerState* samp = nullptr;
    ID3D11Buffer* cbFrame = nullptr; ID3D11Buffer* bonesBuf = nullptr; ID3D11ShaderResourceView* bonesSRV = nullptr;
    ID3D11Buffer* cbScene = nullptr;   // b0
    ID3D11Buffer* cbObject = nullptr;   // b1
    ID3D11Buffer* cbMaterial = nullptr;   // b2
    ID3D11ShaderResourceView* srvBase = nullptr; // t0
    ID3D11ShaderResourceView* srvNorm = nullptr; // t1
    ID3D11ShaderResourceView* srvRMA = nullptr; // t2
    ID3D11SamplerState* sampLinear = nullptr; // s0
    ID3D11SamplerState* sampAniso = nullptr; // s1

    bool createExternalOrFallback(DX11& dx, size_t maxBones, const std::wstring& vsPath, const std::wstring& psPath) {
        std::vector<uint8_t> vsb, psb;
        bool haveExt = ReadWholeFile(vsPath, vsb) && ReadWholeFile(psPath, psb);
        if (haveExt) {
            if (FAILED(dx.dev->CreateVertexShader(vsb.data(), (SIZE_T)vsb.size(), nullptr, &vs))) haveExt = false;
            if (haveExt && FAILED(dx.dev->CreatePixelShader(psb.data(), (SIZE_T)psb.size(), nullptr, &ps))) haveExt = false;
            if (haveExt) {
                D3D11_INPUT_ELEMENT_DESC ild[] = {
     { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,      0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
     { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,      0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
     { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,         0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
     { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,    0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
     { "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT,   0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                };

                if (FAILED(dx.dev->CreateInputLayout(ild, _countof(ild), vsb.data(), (SIZE_T)vsb.size(), &il))) haveExt = false;
            }
            if (haveExt) wprintf(L"[shaders] VS=external, PS=external\n");
        }
        if (!haveExt) {
            wprintf(L"[shaders] external failed; using embedded fallback.\n");
            UINT flags = 0; ID3DBlob* v = nullptr; ID3DBlob* p = nullptr; ID3DBlob* err = nullptr;
            if (FAILED(D3DCompile(gUnifiedHLSL, strlen(gUnifiedHLSL), "unified", nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &v, &err))) {
                if (err) { fwrite(err->GetBufferPointer(), 1, err->GetBufferSize(), stderr); err->Release(); }
                return false;
            }
            if (FAILED(D3DCompile(gUnifiedHLSL, strlen(gUnifiedHLSL), "unified", nullptr, nullptr, "PSMain", "ps_5_0", flags, 0, &p, &err))) {
                if (err) { fwrite(err->GetBufferPointer(), 1, err->GetBufferSize(), stderr); err->Release(); }
                SafeRelease(v); return false;
            }
            if (FAILED(dx.dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs))) { SafeRelease(v); SafeRelease(p); return false; }
            if (FAILED(dx.dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps))) { SafeRelease(v); SafeRelease(p); return false; }
            D3D11_INPUT_ELEMENT_DESC ild[] = {
       { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,      0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
       { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,      0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
       { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,         0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
       { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,    0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
       { "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT,   0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            };

            if (FAILED(dx.dev->CreateInputLayout(ild, _countof(ild), v->GetBufferPointer(), v->GetBufferSize(), &il))) { SafeRelease(v); SafeRelease(p); return false; }
            SafeRelease(v); SafeRelease(p);
        }
        // common buffers
        D3D11_BUFFER_DESC cbd{}; cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cbd.ByteWidth = 192; cbd.Usage = D3D11_USAGE_DYNAMIC; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dx.dev->CreateBuffer(&cbd, nullptr, &cbFrame);
        // you already know ozzJ at call sites; pass maxBones = ozzJ + 1
// bone structured buffer + SRV (you already have this)
        D3D11_BUFFER_DESC bd{};
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = 64;
        bd.ByteWidth = (UINT)(maxBones * 64);
        dx.dev->CreateBuffer(&bd, nullptr, &bonesBuf);

        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_UNKNOWN;
        sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
        sd.BufferEx.FirstElement = 0;
        sd.BufferEx.NumElements = (UINT)maxBones;
        dx.dev->CreateShaderResourceView(bonesBuf, &sd, &bonesSRV);

        // ------------------- NEW: samplers + material/object/scene CBs -------------------

        // s0 linear
        {
            D3D11_SAMPLER_DESC sl{};
            sl.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sl.AddressU = sl.AddressV = sl.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sl.MaxLOD = D3D11_FLOAT32_MAX;
            dx.dev->CreateSamplerState(&sl, &sampLinear);
        }

        // s1 anisotropic (for normal map if you want it)
        {
            D3D11_SAMPLER_DESC sa{};
            sa.Filter = D3D11_FILTER_ANISOTROPIC;
            sa.MaxAnisotropy = 8;
            sa.AddressU = sa.AddressV = sa.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sa.MaxLOD = D3D11_FLOAT32_MAX;
            dx.dev->CreateSamplerState(&sa, &sampAniso);
        }

        // small helper to make dynamic constant buffers
        auto makeCB = [&](UINT bytes, ID3D11Buffer** out)
            {
                D3D11_BUFFER_DESC d{};
                d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                d.ByteWidth = (bytes + 15u) & ~15u; // 16-byte multiple
                d.Usage = D3D11_USAGE_DYNAMIC;
                d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                dx.dev->CreateBuffer(&d, nullptr, out);
            };

        // b0 : Scene (view, proj, viewProj, cameraWS/time/etc). You’ll fill/bind later.
        makeCB(sizeof(float) * 4 * 4 * 3 + sizeof(float) * 4, &cbScene);

        // b1 : Object (world, worldInvT). You’ll fill/bind later.
        makeCB(sizeof(float) * 4 * 4 * 2, &cbObject);

        // b2 : Material (matches your MaterialCB layout). You’ll fill/bind later.
        makeCB(sizeof(float) * 4 * 6 + sizeof(float) * 8, &cbMaterial);
        // -------------------------------------------------------------------------------

        return true;

    }
};

// ------------------- entry -------------------
int main(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    ensure_console(); CoInitializeEx(nullptr, COINIT_MULTITHREADED); InitDeterministicFP();

    const int W0 = 1280, H0 = 720; HWND hwnd = [](HINSTANCE h, int w, int hgt)->HWND {
        WNDCLASS wc{}; wc.hInstance = h; wc.lpszClassName = L"RiftBenchWndDX11"; wc.lpfnWndProc =
            [](HWND h, UINT m, WPARAM w, LPARAM l)->LRESULT {
            switch (m) {
            case WM_ACTIVATE: if (LOWORD(w) != WA_INACTIVE) { SetActiveWindow(h); SetFocus(h); } return 0;
            case WM_CLOSE: case WM_DESTROY: PostQuitMessage(0); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_RBUTTONDOWN: SetForegroundWindow(h); SetActiveWindow(h); SetFocus(h); g_cam.mouseLook = true; ShowCursor(FALSE); SetCapture(h); g_cam.lastMouse.x = LOWORD(l); g_cam.lastMouse.y = HIWORD(l); return 0;
            case WM_RBUTTONUP:   g_cam.mouseLook = false; ReleaseCapture(); ShowCursor(TRUE); return 0;
            case WM_MOUSEWHEEL: {
                short delta = GET_WHEEL_DELTA_WPARAM(w);
                float steps = float(delta) / 120.0f;
                if (g_cam.free) {
                    // free-fly: dolly along forward
                    float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
                    float cp = std::cos(g_cam.pitch), sp = std::sin(g_cam.pitch);
                    dx::XMFLOAT3 fwd{ sy * cp, sp, -cy * cp };
                    float k = g_cam.moveSpeed * 0.5f * steps;
                    g_cam.pos.x += fwd.x * k;
                    g_cam.pos.y += fwd.y * k;
                    g_cam.pos.z += fwd.z * k;
                }
                else {
                    // orbit: zoom (exponential feels nicer)
                    g_cam.orbitDist = std::max(0.05f, g_cam.orbitDist * std::pow(0.9f, steps));
                }
                return 0;
            }
            case WM_MBUTTONDOWN:
                g_cam.mmbPan = true; SetCapture(h);
                g_cam.lastMouse = { (short)LOWORD(l),(short)HIWORD(l) };
                return 0;
            case WM_MBUTTONUP:
                g_cam.mmbPan = false; ReleaseCapture();
                return 0;
            case WM_MOUSEMOVE: {
                POINT p{ (short)LOWORD(l),(short)HIWORD(l) };
                float dxm = float(p.x - g_cam.lastMouse.x), dym = float(p.y - g_cam.lastMouse.y);
                g_cam.lastMouse = p;

                const bool orbiting = (!g_cam.free) || g_cam.altOrbit;
                const float sensX = 0.0025f, sensY = 0.0020f, panSens = 0.0020f;

                if (g_cam.mouseLook) {
                    if (orbiting) {
                        // 360° orbit (wrap azimuth, clamp elevation)
                        g_cam.orbitAz += dxm * sensX;
                        g_cam.orbitEl = std::clamp(g_cam.orbitEl - dym * sensY, -1.553f, +1.553f);
                    }
                    else {
                        // free-look
                        g_cam.yaw += dxm * sensX;
                        g_cam.pitch = std::clamp(g_cam.pitch - dym * sensY, -1.553f, +1.553f);
                    }
                }
                else if (g_cam.mmbPan) {
                    // pan target (orbit) or camera (free) along screen right/up
                    float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
                    dx::XMFLOAT3 right{ cy, 0.f, sy };
                    dx::XMFLOAT3 up{ 0.f, 1.f, 0.f };
                    float scale = panSens * (g_cam.free ? 1.0f : g_cam.orbitDist);
                    dx::XMFLOAT3 delta{
                        -(right.x * dxm + up.x * dym) * scale,
                        -(right.y * dxm + up.y * dym) * scale,
                        -(right.z * dxm + up.z * dym) * scale
                    };
                    if (g_cam.free) {
                        g_cam.pos.x += delta.x; g_cam.pos.y += delta.y; g_cam.pos.z += delta.z;
                    }
                    else {
                        g_cam.target.x += delta.x; g_cam.target.y += delta.y; g_cam.target.z += delta.z;
                    }
                }
                return 0;
            }            case WM_KEYDOWN: {
                const UINT vk = (UINT)w & 0xFF; 
                g_key[vk] = 1;
                const bool first = ((l & 0x40000000) == 0);
                if (vk == VK_MENU) g_cam.altOrbit = true;
                switch (vk) {
                case VK_ESCAPE: if (first) DestroyWindow(h); 
                    break;
                case 'T': if (first) { g_faceFlipY = !g_faceFlipY; wprintf(L"[diag] faceFlipY=%d\n", (int)g_faceFlipY); } break;

                case 'H': if (first) g_cam.free = !g_cam.free; break;
                case 'K': if (first) g_cam.anchorMode = (g_cam.anchorMode + 1) % 3; break;
                case 'R':
                    if (first) {
                        g_cam.yaw = 3.14159265359f;   // π
                        g_cam.pitch = -0.10f;
                    }
                    break;
                case 'F': if (first) { bool dec = (GetKeyState(VK_SHIFT) & 0x8000) != 0; g_cam.fovDeg = std::clamp(g_cam.fovDeg + (dec ? -5.f : 5.f), 30.f, 100.f); } break;
                case VK_OEM_4: if (first) g_cam.orbitDist = std::max(0.5f, g_cam.orbitDist - 0.5f); break;
                case VK_OEM_6: if (first) g_cam.orbitDist = std::min(100.0f, g_cam.orbitDist + 0.5f); break;
                case VK_OEM_PERIOD:  // '.'
                    if (first && !g_clipNames.empty() && g_pkg && g_play) {
                        int ni = (g_clipIdx + 1 + (int)g_clipNames.size()) % (int)g_clipNames.size();
                        const char* nm = g_clipNames[(size_t)ni].c_str();
                        if (auto* c = g_pkg->bank.get(nm)) {
                            g_play->bind(&g_pkg->rig, c);
                            g_play->seekNormalized(0.f);
                            g_clipIdx = ni;
                            wprintf(L"[diag] clip=\"%hs\" tracks=%d dur=%.3fs\n", nm, c->num_tracks(), c->duration());
                        }
                    }
                    break;

                case VK_OEM_COMMA:   // ','
                    if (first && !g_clipNames.empty() && g_pkg && g_play) {
                        int pi = (g_clipIdx - 1 + (int)g_clipNames.size()) % (int)g_clipNames.size();
                        const char* nm = g_clipNames[(size_t)pi].c_str();
                        if (auto* c = g_pkg->bank.get(nm)) {
                            g_play->bind(&g_pkg->rig, c);
                            g_play->seekNormalized(0.f);
                            g_clipIdx = pi;
                            wprintf(L"[diag] clip=\"%hs\" tracks=%d dur=%.3fs\n", nm, c->num_tracks(), c->duration());
                        }
                    }
                    break;

                }
            } return 0;
            case WM_KEYUP: g_key[(UINT)w & 0xFF] = 0; 
                if (((UINT)w & 0xFF) == VK_MENU) g_cam.altOrbit = false;
                return 0;
            case WM_SIZE: g_winW = LOWORD(l); g_winH = HIWORD(l); return 0;

            }
            return DefWindowProc(h, m, w, l);
            };
        RegisterClass(&wc);
        DWORD ws = WS_OVERLAPPEDWINDOW; RECT r{ 0,0,w,hgt }; AdjustWindowRect(&r, ws, FALSE);
        return CreateWindow(wc.lpszClassName, L"RiftRenderer — OZZ Skinned (DX11, CM)", ws | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, h, nullptr);
        }(hi, W0, H0);
    if (!hwnd) return 1;

    DX11 dx; if (!dx.init(hwnd, W0, H0)) { MessageBox(hwnd, L"D3D11 init failed", L"DX11", MB_ICONERROR); return 2; }

    std::wstring exeRoot = GetExeDirW();
    const std::wstring dataShaders = exeRoot + L"\\data\\shaders\\hlsl\\";
    const std::wstring vsCSO = dataShaders + L"RRF_CompatVS.cso";
    const std::wstring psCSO = dataShaders + L"RRF_CompatPS.cso";

    const std::wstring relSkeleton = L"Animations\\AnimationLibrary_Godot_Standard\\skeleton.ozz";
    const std::wstring absSkeleton = exeRoot + L"\\" + relSkeleton;
    const std::wstring meshPath = exeRoot + L"\\Superhuman_Man.glb";

    wprintf(L"[paths] root=%ls\n", exeRoot.c_str());
    wprintf(L"[paths] mesh=%ls\n", meshPath.c_str());
    wprintf(L"[paths] skeleton=%ls\n", absSkeleton.c_str());
    wprintf(L"[paths] shaders=%ls\n", dataShaders.c_str());

    // GLTF
    rr::GLTFScene rig{}; {
        std::string err;
        if (!std::filesystem::exists(meshPath) || !rr::LoadGLB(meshPath.c_str(), rig, &err)) {
            wchar_t msg[768]; swprintf(msg, 768, L"GLB load failed:\n%ls\nerr='%hs'", meshPath.c_str(), err.c_str());
            MessageBox(hwnd, msg, L"RiftRenderer", MB_ICONERROR); return 3;
        }
    }
    rr::Pose rigBindPose{}; rr::BuildBindPose(rig, rigBindPose); rr::ComputeGlobals(rig.skin, rigBindPose);

    // OZZ skeleton + clips
    if (!std::filesystem::exists(absSkeleton)) { wchar_t msg[768]; swprintf(msg, 768, L"Missing skeleton:\n%ls", absSkeleton.c_str()); MessageBox(hwnd, msg, L"OZZ", MB_ICONERROR); return 4; }
    std::vector<std::pair<std::string, std::string>> nameToFile; {
        const std::wstring relPrefix = L"Animations\\AnimationLibrary_Godot_Standard\\clips";
        const std::wstring absDir = exeRoot + L"\\" + relPrefix;
        WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((absDir + L"\\*.ozz").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::wstring fname(fd.cFileName), stem = fname; size_t dot = stem.find_last_of(L'.'); if (dot != std::wstring::npos) stem.resize(dot);
                std::wstring relW = relPrefix + L"\\" + fname;
                nameToFile.emplace_back(std::string(stem.begin(), stem.end()), std::string(relW.begin(), relW.end()));
            } while (FindNextFileW(h, &fd)); FindClose(h);
        }
    }
    if (nameToFile.empty()) { MessageBox(hwnd, L"No .ozz animations under Animations/.../clips", L"OZZ", MB_ICONERROR); return 5; }

    RF::RigPackage ozzPkg; std::string root8(exeRoot.begin(), exeRoot.end());
    if (!ozzPkg.load(root8, nameToFile)) { MessageBox(hwnd, L"RigPackage::load failed.", L"OZZ", MB_ICONERROR); return 6; }

    // build clip list
    g_clipNames.clear();
    for (const auto& p : nameToFile) if (const auto* c = ozzPkg.bank.get(p.first.c_str())) if (c->num_tracks() == ozzPkg.rig.numJoints()) g_clipNames.push_back(p.first);

    if (g_clipNames.empty()) { MessageBox(hwnd, L"No bindable .ozz clips found.", L"OZZ", MB_ICONERROR); return 7; }
    RF::Player ozzPlayer; int startIdx = 0; {
        const char* prefer[] = { "Walk_Loop","Idle_Loop","Jog_Fwd_Loop","Sprint_Loop" };
        for (const char* n : prefer) {
            auto it = std::find_if(g_clipNames.begin(), g_clipNames.end(), [&](const std::string& s) { return _stricmp(s.c_str(), n) == 0; });
            if (it != g_clipNames.end()) { startIdx = (int)(it - g_clipNames.begin()); break; }
        }
    }
    g_pkg = &ozzPkg;
    g_play = &ozzPlayer;

    BindClip(ozzPkg, ozzPlayer, startIdx);
    RF::RigPackage* g_pkg_ptr = &ozzPkg; RF::Player* g_play_ptr = &ozzPlayer; (void)g_pkg_ptr; (void)g_play_ptr;

    // hips index
    g_hipsIndex = 0; {
        auto names = ozzPkg.rig.skeleton.joint_names();
        for (int i = 0; i < ozzPkg.rig.numJoints(); ++i) {
            std::string n = names[i]; std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) {return (char)std::tolower(c); });
            if (n == "hips" || n == "pelvis" || n == "def-hips") { g_hipsIndex = i; break; }
        }
    }

    // GLTF→OZZ remap
    const int glbJ = (int)rig.skin.joints.size();
    const int ozzJ = ozzPkg.rig.numJoints();
    std::vector<int> gltfToOzz(glbJ, -1);
    {
        std::wstring jsonPath = exeRoot + L"\\remap.json";
        std::vector<int> fromJson;
        if (LoadRemapJSON(jsonPath.c_str(), fromJson) && (int)fromJson.size() == glbJ) {
            gltfToOzz = std::move(fromJson);
            printf("[remap] using remap.json (%d entries)\n", glbJ);
        }
        else {
            // fallback heuristic: pose match
            std::vector<ozz::math::Float4x4> ozzRef;
            { // TPose/Idle ref
                int tpose = -1; const char* prefer[] = { "A_TPose","TPose","Idle_Loop","Idle" };
                for (int p = 0; p < 4; ++p) for (size_t i = 0; i < nameToFile.size(); ++i)
                    if (_stricmp(nameToFile[i].first.c_str(), prefer[p]) == 0) { tpose = (int)i; break; }
                RF::Player bak = ozzPlayer; if (tpose >= 0) { if (const auto* ref = ozzPkg.bank.get(nameToFile[(size_t)tpose].first.c_str())) { ozzPlayer.bind(&ozzPkg.rig, ref); ozzPlayer.tick(0.0f); } }
                const ozz::math::Float4x4* P = ozzPlayer.palette(); int N = ozzPlayer.paletteSize(); ozzRef.assign(P, P + std::max(0, N)); ozzPlayer = bak;
            }
            const float TH = 1e-1f;
            for (int gj = 0; gj < glbJ; ++gj) {
                int node = rig.skin.joints[(size_t)gj];
                if (node < 0 || (size_t)node >= rigBindPose.global.size()) continue;
                const auto& Gm = rigBindPose.global[(size_t)node];
                float best = FLT_MAX; int bestK = -1;
                for (int k = 0; k < (int)ozzRef.size(); ++k) {
                    alignas(16) float b[16]; std::memcpy(b, &ozzRef[(size_t)k], 64);
                    float d = 0.f; for (int r = 0; r < 3; ++r) { int base = r * 4; for (int c = 0; c < 4; ++c) { float e = Gm[base + c] - b[base + c]; d += e * e; } }
                    if (d < best) { best = d; bestK = k; }
                }
                if (bestK >= 0 && best <= TH) gltfToOzz[gj] = bestK;
                else gltfToOzz[gj] = gj < ozzJ ? gj : ozzJ - 1;
            }
        }
    }

    // skin-parent inside GLTF skin (for hardmap)
    std::unordered_map<int, int> nodeToSkin; nodeToSkin.reserve(glbJ);
    for (int t = 0; t < glbJ; ++t) nodeToSkin[rig.skin.joints[t]] = t;
    std::vector<int> skinParent(glbJ, -1);
    for (int t = 0; t < glbJ; ++t) {
        int node = rig.skin.joints[t];
        int pNode = (node >= 0 && (size_t)node < rig.skin.nodeParent.size()) ? rig.skin.nodeParent[(size_t)node] : -1;
        auto it = nodeToSkin.find(pNode); if (it != nodeToSkin.end()) skinParent[t] = it->second;
    }

    // weighted usage and hard-map
    std::vector<uint32_t> used; BuildUsedByJoint(rig.mesh.vertices.data(), rig.mesh.stride, rig.mesh.vertices.size() / rig.mesh.stride, glbJ, used);
    HardMapUnmappedToAncestor(gltfToOzz, skinParent, (g_hipsIndex >= 0) ? g_hipsIndex : 0);

    // invBind GLB → OZZ order (choose dominant GLB joint if duplicates)
    std::vector<std::array<float, 16>> invBindGLB_OZZ((size_t)ozzJ, kI4);
    std::vector<uint32_t> bestCount((size_t)ozzJ, 0);
    for (int gj = 0; gj < glbJ; ++gj) {
        int oi = gltfToOzz[(size_t)gj]; if (oi < 0 || oi >= ozzJ) continue;
        const uint32_t cnt = (gj >= 0 && (size_t)gj < used.size()) ? used[(size_t)gj] : 0u;
        if (cnt >= bestCount[(size_t)oi]) { invBindGLB_OZZ[(size_t)oi] = rig.skin.invBind[(size_t)gj]; bestCount[(size_t)oi] = cnt; }
    }
    const int ROOT_IDX = ozzJ;

    // build VB/IB
    struct VSkinned {
        float    px, py, pz;        //  0
        float    nx, ny, nz;        // 12
        float    u, v;              // 24
        uint32_t j0, j1, j2, j3;    // 32
        float    w0, w1, w2, w3;    // 48
    };
    static_assert(sizeof(VSkinned) == 64, "VSkinned must be 64 bytes");
    const uint8_t* srcVB = rig.mesh.vertices.data(); const uint32_t stride = rig.mesh.stride; const size_t vcount = stride ? (rig.mesh.vertices.size() / stride) : 0;
    const uint32_t indexCount = (uint32_t)rig.mesh.indices.size();
    std::vector<VSkinned> vb(vcount);
    size_t zeroW = 0;
    for (size_t i = 0; i < vcount; ++i) {
        const uint8_t* s = srcVB + i * stride;

        VSkinned v{};
        // pos / nrm / uv (unchanged)
        std::memcpy(&v.px, s + 0, 12);
        std::memcpy(&v.nx, s + 12, 12);
        std::memcpy(&v.u, s + 24, 8);

        // --- CORRECT READS: joints = u32x4 @ +32, weights = float4 @ +48 ---
        const uint32_t* j32 = reinterpret_cast<const uint32_t*>(s + 32);
        const float* w4 = reinterpret_cast<const float*>(s + 48);

        // Normalize weights defensively
        float ww0 = w4[0], ww1 = w4[1], ww2 = w4[2], ww3 = w4[3];
        float sum = ww0 + ww1 + ww2 + ww3;
        if (sum > 1e-8f) { float inv = 1.0f / sum; ww0 *= inv; ww1 *= inv; ww2 *= inv; ww3 *= inv; }
        else { ww0 = 1.0f; ww1 = ww2 = ww3 = 0.0f; ++zeroW; }

        // Map GLTF joint index -> OZZ index; -1 => ROOT_IDX
        auto mapClamp = [&, ROOT_IDX](int gltfJoint)->uint32_t {
            int oi = (gltfJoint >= 0 && gltfJoint < glbJ) ? gltfToOzz[(size_t)gltfJoint] : -1;
            if (oi < 0) return (uint32_t)ROOT_IDX;  // redirect -1 to ROOT
            if (oi >= ozzJ) oi = ozzJ - 1;
            return (uint32_t)oi;
            };

        v.j0 = mapClamp((int)j32[0]);
        v.j1 = mapClamp((int)j32[1]);
        v.j2 = mapClamp((int)j32[2]);
        v.j3 = mapClamp((int)j32[3]);

        v.w0 = ww0; v.w1 = ww1; v.w2 = ww2; v.w3 = ww3;

        vb[i] = v;
    }

    printf("[vb] vcount=%zu zeroW=%zu (ozzJoints=%d)\n", vcount, zeroW, ozzJ);
    const uint32_t* idx32 = reinterpret_cast<const uint32_t*>(rig.mesh.indices.data());
    std::vector<uint32_t> ib(indexCount); std::memcpy(ib.data(), idx32, indexCount * 4);
    ID3D11Buffer* VB = nullptr; ID3D11Buffer* IB = nullptr;
    {
        D3D11_BUFFER_DESC bd{}; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.ByteWidth = (UINT)(vb.size() * sizeof(VSkinned));
        D3D11_SUBRESOURCE_DATA sd{ vb.data(), 0, 0 }; dx.dev->CreateBuffer(&bd, &sd, &VB);
        bd = {}; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; bd.ByteWidth = (UINT)(ib.size() * sizeof(uint32_t)); sd = { ib.data(),0,0 }; dx.dev->CreateBuffer(&bd, &sd, &IB);
        if (!VB || !IB) { MessageBox(hwnd, L"VB/IB create failed", L"DX11", MB_ICONERROR); return 8; }
    }

    // shaders
    Shaders sh; if (!sh.createExternalOrFallback(dx, (size_t)std::max(ozzJ + 1, 1), vsCSO, psCSO)) { MessageBox(hwnd, L"Shader create/compile failed", L"DX11", MB_ICONERROR); return 9; }
    // ---- load materials file & select one ----
    std::unordered_map<std::string, MaterialCPU> matLib;
    LoadMaterialsV1(exeRoot + L"\\data\\materials\\materials_v1.json", matLib);
    MaterialCPU activeMat{};
    if (auto it = matLib.find("ELM_CLAY"); it != matLib.end()) activeMat = it->second;

    // ---- load Superhuman Man texture set ----
    TexSet man = LoadTexSet_SuperhumanMan(dx.dev, exeRoot);
    wprintf(L"[tex] man.base=%p  man.norm=%p  man.rma=%p\n", man.base, man.norm, man.rma);

    // optional albedo
    ID3D11ShaderResourceView* Tex = nullptr; {
        std::wstring alb = exeRoot + L"\\albedo.png"; if (std::filesystem::exists(alb)) {
            IWICImagingFactory* f = nullptr; IWICBitmapDecoder* d = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
                SUCCEEDED(f->CreateDecoderFromFilename(alb.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d)) &&
                SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
                SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                UINT w = 0, h = 0; fr->GetSize(&w, &h); std::vector<uint8_t> rgba((size_t)w * h * 4); cv->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data());
                D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE; td.Usage = D3D11_USAGE_IMMUTABLE;
                D3D11_SUBRESOURCE_DATA srd{ rgba.data(), w * 4, 0 }; ID3D11Texture2D* t2 = nullptr; if (SUCCEEDED(dx.dev->CreateTexture2D(&td, &srd, &t2))) { dx.dev->CreateShaderResourceView(t2, nullptr, &Tex); t2->Release(); }
            }
            if (cv) cv->Release(); if (fr) fr->Release(); if (d) d->Release(); if (f) f->Release();
        }
    }

    // camera bootstrap (bounds)
    auto compute_bounds = [&]() {
        float mn[3] = { FLT_MAX,FLT_MAX,FLT_MAX }, mx[3] = { -FLT_MAX,-FLT_MAX,-FLT_MAX };
        for (size_t i = 0; i < vcount; ++i) {
            const float* p = reinterpret_cast<const float*>((const uint8_t*)vb.data() + i * sizeof(VSkinned));
            mn[0] = std::min(mn[0], p[0]); mn[1] = std::min(mn[1], p[1]); mn[2] = std::min(mn[2], p[2]);
            mx[0] = std::max(mx[0], p[0]); mx[1] = std::max(mx[1], p[1]); mx[2] = std::max(mx[2], p[2]);
        }
        dx::XMFLOAT3 c{ (mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f, (mn[2] + mx[2]) * 0.5f };
        float rx = mx[0] - mn[0], ry = mx[1] - mn[1], rz = mx[2] - mn[2];
        float r = 0.5f * std::sqrt(rx * rx + ry * ry + rz * rz);
        return std::pair<dx::XMFLOAT3, float>(c, r);
        };
    auto [C, R] = compute_bounds();
    g_cam.anchorCached = C;

    // Start in ORBIT for stable framing
    g_cam.free = false;
    g_cam.yaw = 3.14159265359f;  
    g_cam.pitch = -0.10f;
    //g_cam.orbitDist = FitOrbitDistForSphere(R, g_cam.fovDeg, aspect0, 1.15f);
    g_cam.target = C;
    // Use the real swapchain aspect
    float aspect0 = float(std::max(1, dx.W)) / float(std::max(1, dx.H));

    // Fit orbit distance from bounds + FOV so the whole mesh is in view
    g_cam.orbitDist = FitOrbitDistForSphere(R, g_cam.fovDeg, aspect0, 1.15f);

    // Place the camera on +Z looking at center
    g_cam.pos = { C.x, C.y, C.z + g_cam.orbitDist };
    g_cam.at = C;

    // material/debug (force skinned branch)
    struct { float baseColor[4]; float hasAlbedo; float unlit; float _pad[2]; } mat{};
    mat.baseColor[0] = mat.baseColor[1] = mat.baseColor[2] = 1.0f; mat.baseColor[3] = 1.0f;
    mat.hasAlbedo = man.base ? 1.0f : 0.0f; mat.unlit = 0.0f;
    struct { float x, y, z, w; } debugVec{ 2,0,0,0 }; // 2=Skinned

    float t = 0.f, speed = 1.f; bool playing = true;
    auto edge = [&](SHORT s, bool& prev) { bool now = (s & 0x8000) != 0; bool e = now && !prev; prev = now; return e; };
    bool pSp = false, pL = false, pR = false, pPlus = false, pMinus = false, pF1 = false, pF2 = false, pF3 = false, pF4 = false, pF6 = false, pF8 = false, pF9 = false;
    bool noSkin = false, flipW = false, identityGm = false, useAlbedo = Tex != nullptr;

    // 1x1 white
    ID3D11ShaderResourceView* white1x1 = nullptr; {
        uint32_t px = 0xffffffff;
        D3D11_TEXTURE2D_DESC td{}; td.Width = 1; td.Height = 1; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA srd{ &px, 4, 0 }; ID3D11Texture2D* t2 = nullptr; dx.dev->CreateTexture2D(&td, &srd, &t2);
        if (t2) { dx.dev->CreateShaderResourceView(t2, nullptr, &white1x1); t2->Release(); }
    }

    bool running = true; auto tPrev = std::chrono::high_resolution_clock::now();

    while (running) {
        MSG msg{}; while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) running = false; TranslateMessage(&msg); DispatchMessage(&msg); }
        if (!running) break;

        // hotkeys
        if (edge(GetAsyncKeyState(VK_SPACE), pSp)) { playing = !playing; wprintf(L"[diag] play=%d\n", (int)playing); }
        if (edge(GetAsyncKeyState(VK_OEM_PLUS), pPlus)) { speed = std::min(4.f, speed * 1.25f); wprintf(L"[diag] +, speed=%.2f\n", speed); }
        if (edge(GetAsyncKeyState(VK_OEM_MINUS), pMinus)) { speed = std::max(0.25f, speed / 1.25f); wprintf(L"[diag] -, speed=%.2f\n", speed); }
        if (edge(GetAsyncKeyState(VK_LEFT), pL)) { t = std::max(0.f, t - 0.1f); float dur = std::max(ozzPlayer.duration(), 1e-6f); ozzPlayer.seekNormalized(std::clamp(t / dur, 0.f, 1.f)); wprintf(L"[diag] step-\n"); }
        if (edge(GetAsyncKeyState(VK_RIGHT), pR)) { t += 0.1f; float dur = std::max(ozzPlayer.duration(), 1e-6f); ozzPlayer.seekNormalized(std::clamp(t / dur, 0.f, 1.f)); wprintf(L"[diag] step+\n"); }
        if (edge(GetAsyncKeyState(VK_F1), pF1)) { mat.unlit = (mat.unlit > 0.5f) ? 0.f : 1.f; wprintf(L"[diag] unlit=%d\n", (int)(mat.unlit > 0.5f)); }
        if (edge(GetAsyncKeyState(VK_F2), pF2)) { noSkin = !noSkin; debugVec.x = 2.0f; wprintf(L"[diag] id-palette=%d (skinned path)\n", (int)noSkin); }
        if (edge(GetAsyncKeyState(VK_F3), pF3)) { flipW = !flipW; wprintf(L"[diag] flipW=%d\n", (int)flipW); }
        if (edge(GetAsyncKeyState(VK_F4), pF4)) { identityGm = !identityGm; wprintf(L"[diag] idGm=%d\n", (int)identityGm); }
        if (edge(GetAsyncKeyState(VK_F6), pF6)) { useAlbedo = !useAlbedo; mat.hasAlbedo = useAlbedo ? 1.f : 0.f; wprintf(L"[diag] albedo=%d\n", (int)useAlbedo); }
        if (edge(GetAsyncKeyState(VK_F8), pF8)) { wprintf(L"[diag] manual\n"); }
        if (edge(GetAsyncKeyState(VK_F9), pF9)) { debugVec.x = 2.0f; wprintf(L"[diag] mode=2 (Skinned)\n"); }

        auto tNow = std::chrono::high_resolution_clock::now();
        float dtMove = std::chrono::duration<float>(tNow - tPrev).count(); tPrev = tNow;
        if (playing) { ozzPlayer.tick(1.0f / 60.0f * speed); t = ozzPlayer.time(); }

        RECT rc{}; GetClientRect(hwnd, &rc);
        int WW = std::max(1, (int)(rc.right - rc.left));
        int HH = std::max(1, (int)(rc.bottom - rc.top));
        if (WW != dx.W || HH != dx.H) dx.resize(WW, HH);

        std::array<float, 16> GmAnchor = ComputeMeshWorld_NoReflect(rig, rigBindPose, false);
        UpdateCamera(dtMove, GmAnchor, ozzPlayer.palette(), ozzPlayer.paletteSize(), C); // <-- keep anchoring to real bounds


        float aspect = float(std::max(1, dx.W)) / float(std::max(1, dx.H));

        // Derive near/far from current fit. Keep near not-too-tiny for precision.
        const float nearZ = std::max(0.10f, 0.03f * g_cam.orbitDist);
        const float farZ = nearZ + (g_cam.orbitDist + 6.0f * R) * 4.0f;


        dx::XMMATRIX V = BuildViewFromCamera(g_cam);
        dx::XMMATRIX P = dx::XMMatrixPerspectiveFovLH(Deg2Rad(g_cam.fovDeg), aspect, nearZ, farZ);

        // If your shader uses matrix-on-left and you’re currently drawing correctly with V*P,
        // keep this order:
        dx::XMFLOAT4X4 vpCM;
        dx::XMStoreFloat4x4(&vpCM, dx::XMMatrixTranspose(V* P)); // or switch to P*V if you later fix your VS to expect that
        //dx::XMStoreFloat4x4(&vpCM, dx::XMMatrixTranspose(P*V));
        std::array<float, 16> VP; std::memcpy(VP.data(), &vpCM, 64);

        std::array<float, 16> modelT = kI4;

        float clear[4] = { 0x18 / 255.f, 0x1A / 255.f, 0x20 / 255.f, 1.0f };
        dx.beginFrame(clear);

        // ====== Build bone palette (ANIMATED, COLUMN-MAJOR) ======

 // +1 for the special ROOT slot
        std::vector<std::array<float, 16>> bones((size_t)ozzJ + 1, kI4);

        bool reflected = false;  // keep this up here once
        std::array<float, 16> baseWorld =
            ComputeMeshWorld_NoReflect(rig, rigBindPose, identityGm, &reflected);
        const ozz::math::Float4x4* ozzM = ozzPlayer.palette();
        int ozzN = ozzPlayer.paletteSize();

        if (!noSkin && ozzM && ozzN >= ozzJ) {
            for (int j = 0; j < ozzJ; ++j) {
                std::array<float, 16> Wj; std::memcpy(Wj.data(), &ozzM[j], 64); // OZZ world (CM)
                const auto& InvBind = invBindGLB_OZZ[(size_t)j];               // CM
                bones[(size_t)j] = mul_col(baseWorld, mul_col(Wj, InvBind));   // CM
            }
        }
        else {
            for (int j = 0; j < ozzJ; ++j) bones[(size_t)j] = baseWorld;       // T-pose fallback
        }
        const std::array<float, 16> Ry180{ -1,0,0,0,  0,1,0,0,  0,0,-1,0,  0,0,0,1 }; // column-major
        if (g_faceFlipY) baseWorld = mul_col(baseWorld, Ry180);

        // ROOT slot: skin “unmapped/-1” joints rigidly to the mesh/world transform
        bones[(size_t)ROOT_IDX] = baseWorld;

        // Upload bones (includes ROOT)
        {
            D3D11_MAPPED_SUBRESOURCE map{};
            dx.ctx->Map(sh.bonesBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &map);
            std::memcpy(map.pData, bones.data(), bones.size() * sizeof(bones[0]));
            dx.ctx->Unmap(sh.bonesBuf, 0);
        }
 /*       printf("[anim] palSize=%d ozzJ=%d bones=%zu\n",
            ozzPlayer.paletteSize(), ozzJ, bones.size());
*/
        
        // Update CB
        struct CBFrame { float VP[16]; float M[16]; float mat0[4]; float mat1[4]; float dbg[4]; } cb{};
        std::memcpy(cb.VP, VP.data(), 64); std::memcpy(cb.M, modelT.data(), 64);
        cb.mat0[0] = mat.baseColor[0]; cb.mat0[1] = mat.baseColor[1]; cb.mat0[2] = mat.baseColor[2]; cb.mat0[3] = 1.0f;
        cb.mat1[0] = mat.hasAlbedo; cb.mat1[1] = mat.unlit; cb.mat1[2] = 0; cb.mat1[3] = 0;
        cb.dbg[0] = debugVec.x; cb.dbg[1] = debugVec.y; cb.dbg[2] = debugVec.z; cb.dbg[3] = debugVec.w;
        { D3D11_MAPPED_SUBRESOURCE m{}; dx.ctx->Map(sh.cbFrame, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); std::memcpy(m.pData, &cb, sizeof(cb)); dx.ctx->Unmap(sh.cbFrame, 0); }
        // --- MaterialCB → b2 ---
        struct MaterialCB_GPU {
            float baseColor[4];
            float emissiveColor[4];
            float absorption[4];
            float metallic, roughness, transmission, thickness;
            float ior, sss, clearcoat, clearcoatRough;
            float anisotropy; uint32_t flags; float rimPower; float rimGain;
            float _padM[2];
        } M{};

        std::memcpy(M.baseColor, activeMat.baseColor, 16);
        std::memcpy(M.emissiveColor, activeMat.emissive, 16);
        std::memcpy(M.absorption, activeMat.absorption, 16);
        M.metallic = activeMat.metallic;
        M.roughness = activeMat.roughness;
        M.transmission = activeMat.transmission;
        M.thickness = activeMat.thickness;
        M.ior = activeMat.ior;
        M.sss = activeMat.sss;
        M.clearcoat = activeMat.clearcoat;
        M.clearcoatRough = activeMat.clearcoatRough;
        M.anisotropy = activeMat.anisotropy;
        M.flags = activeMat.flags;
        M.rimPower = activeMat.rimPower;
        M.rimGain = activeMat.rimGain;

        {
            D3D11_MAPPED_SUBRESOURCE mm{};
            dx.ctx->Map(sh.cbMaterial, 0, D3D11_MAP_WRITE_DISCARD, 0, &mm);
            std::memcpy(mm.pData, &M, sizeof(M));
            dx.ctx->Unmap(sh.cbMaterial, 0);
        }
        dx.ctx->PSSetConstantBuffers(2, 1, &sh.cbMaterial); // b2

        // --- Textures / samplers (for current embedded PS) ---
        // bonesSRV is bound at VS t0 already; PS albedo must be at t1 per your HLSL
        ID3D11ShaderResourceView* ps_t1 = man.base ? man.base : white1x1;
        dx.ctx->PSSetShaderResources(1, 1, &ps_t1);  // t1 = tex0 in your minimal PS
        dx.ctx->PSSetShaderResources(0, 1, &ps_t1);  // t1 = tex0 in your minimal PS

        // (Optional) also bind normal/roughness now for your PBR shader (they’ll be ignored by the embedded PS)
        dx.ctx->PSSetShaderResources(2, 1, &man.norm); // t2
        dx.ctx->PSSetShaderResources(3, 1, &man.rma);  // t3 (roughness or RMA pack)

        // s0 linear, s1 aniso
        ID3D11SamplerState* psSamp[2] = { sh.sampLinear, sh.sampAniso };
        dx.ctx->PSSetSamplers(0, 2, psSamp);

        // Bind pipeline
        UINT strideVB = sizeof(VSkinned), offsVB = 0;
        dx.ctx->IASetVertexBuffers(0, 1, &VB, &strideVB, &offsVB);
        dx.ctx->IASetIndexBuffer(IB, DXGI_FORMAT_R32_UINT, 0);
        dx.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        dx.ctx->IASetInputLayout(sh.il);
        dx.ctx->VSSetShader(sh.vs, nullptr, 0);
        dx.ctx->PSSetShader(sh.ps, nullptr, 0);
        dx.ctx->VSSetConstantBuffers(0, 1, &sh.cbFrame);
        dx.ctx->VSSetShaderResources(0, 1, &sh.bonesSRV);
        // s0 = linear (and you can also bind s1 if your shader later uses it)
        ID3D11SamplerState* sams[1] = { sh.sampLinear };
        dx.ctx->PSSetSamplers(0, 1, sams);
        //ID3D11ShaderResourceView* srv = (useAlbedo && Tex) ? Tex : white1x1;
        //dx.ctx->PSSetShaderResources(1, 1, &srv);
        dx.ctx->RSSetState((reflected^ flipW) ? dx.rs_flip : dx.rs_cullCW);
        //dx.ctx->RSSetState(dx.rs_flip);
        dx.ctx->DrawIndexed(indexCount, 0, 0);
        dx.present();
        Sleep(1);
    }

    SafeRelease(Tex);
    return 0;

}
