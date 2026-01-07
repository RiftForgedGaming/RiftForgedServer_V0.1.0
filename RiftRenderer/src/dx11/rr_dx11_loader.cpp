//#define NOMINMAX
//#include <windows.h>
//#include "pch.h"
//#include <d3d11.h>
//#include <filesystem>
//#include <unordered_map>
//#include <unordered_set>
//#include <string>
//#include <vector>
//#include <algorithm>
//#include <spdlog/spdlog.h>
//#include "include/RiftAnimations/RiftAnimations.hpp"
//// Isolated tinygltf implementation
//#define TINYGLTF_IMPLEMENTATION
//#define TINYGLTF_NO_STB_IMAGE
//#define TINYGLTF_NO_STB_IMAGE_WRITE
//#define TINYGLTF_NO_EXTERNAL_IMAGE
//#include "tiny_gltf.h"
//
//#include "include/RiftRenderer/rr_dx11.hpp"
//
//namespace rr {
//    // Helper to convert Ozz Matrix to std::array for our GPU structure
//    static std::array<float, 16> RMatFromOzz(const ozz::math::Float4x4& m) {
//        std::array<float, 16> out;
//        const float* src = (const float*)&m;
//        for (int i = 0; i < 16; ++i) out[i] = src[i];
//        return out;
//    }
//    // -----------------------------------------------------------------------------
//    // Internal Helper Structures for the Loader
//    // -----------------------------------------------------------------------------
//
//    struct ParsedName {
//        std::string base;
//        std::string side;
//        int ordinal = -1;
//    };
//
//    // -----------------------------------------------------------------------------
//    // Canonicalization and Fuzzy Matching Logic
//    // -----------------------------------------------------------------------------
//
//    static std::string Canon(std::string s) {
//        for (auto& c : s) c = (char)std::tolower((unsigned char)c);
//
//        static const char* pre[] = {
//            "mixamorig:","mixamo:","armature/","armature|","armature_",
//            "rig:","rig/","skeleton/","skeleton|","skeleton_",
//            "root/","root|","root_","def-","def_"
//        };
//
//        for (const char* p : pre) {
//            size_t L = std::strlen(p);
//            if (s.rfind(p, 0) == 0) {
//                s.erase(0, L);
//                break;
//            }
//        }
//
//        std::string t;
//        t.reserve(s.size());
//        for (char c : s) {
//            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
//                t.push_back(c);
//        }
//        return t;
//    }
//
//    static ParsedName ParseCanon(const std::string& c) {
//        ParsedName o;
//        std::string s = c;
//
//        if (!s.empty() && (s.back() == 'l' || s.back() == 'r')) {
//            o.side = s.substr(s.size() - 1);
//            s.pop_back();
//        }
//
//        size_t pos = s.size();
//        while (pos > 0 && std::isdigit((unsigned char)s[pos - 1])) --pos;
//
//        if (pos < s.size()) {
//            o.ordinal = std::stoi(s.substr(pos));
//            s.erase(pos);
//        }
//
//        o.base = s;
//        // Standardizing synonyms
//        if (o.base == "pelvis") o.base = "hips";
//        else if (o.base == "clavicle") o.base = "shoulder";
//        else if (o.base == "upperarm") o.base = "arm";
//        else if (o.base == "lowerarm") o.base = "forearm";
//        else if (o.base == "calf") o.base = "shin";
//        else if (o.base == "ball" || o.base == "ballleaf") o.base = "toe";
//        else if (o.base == "neck01") o.base = "neck";
//
//        return o;
//    }
//
//    static int ScoreMatch(const std::string& ozzCanon, const ParsedName& q) {
//        int s = 0;
//        auto SideTag = [](const std::string& sc) -> char {
//            if (!sc.empty()) {
//                char last = sc.back();
//                if (last == 'l' || last == 'r') return last;
//            }
//            if (sc.find("left") != std::string::npos) return 'l';
//            if (sc.find("right") != std::string::npos) return 'r';
//            return 0;
//            };
//
//        if (!q.side.empty()) {
//            char oz = SideTag(ozzCanon);
//            if (oz && oz != q.side[0]) return -999; // Strict mismatch on side
//            s += (oz == q.side[0]) ? 8 : 1;
//        }
//        else {
//            s += 1;
//        }
//
//        // Heuristic base name checks
//        auto BaseOrSyn = [](const std::string& ozz, const std::string& b) {
//            if (ozz.find(b) != std::string::npos) return true;
//            if (b == "hips") return ozz.find("pelvis") != std::string::npos || ozz.find("hip") != std::string::npos;
//            if (b == "shin") return ozz.find("calf") != std::string::npos || ozz.find("leg") != std::string::npos;
//            return false;
//            };
//
//        if (BaseOrSyn(ozzCanon, q.base)) s += 6;
//        if (q.ordinal > 0) {
//            if (ozzCanon.find(std::to_string(q.ordinal)) != std::string::npos) s += 2;
//        }
//        else {
//            s += 1;
//        }
//
//        if (ozzCanon == q.base) s += 2;
//        return s;
//    }
//
//    // -----------------------------------------------------------------------------
//    // Accessor Helpers
//    // -----------------------------------------------------------------------------
//
//    static bool ReadIndices(const tinygltf::Model& m, const tinygltf::Accessor& acc, std::vector<uint32_t>& out) {
//        if (acc.bufferView < 0) return false;
//        const auto& bv = m.bufferViews[acc.bufferView];
//        const auto& buf = m.buffers[bv.buffer];
//        const uint8_t* src = buf.data.data() + bv.byteOffset + acc.byteOffset;
//
//        out.resize(acc.count);
//        for (size_t i = 0; i < acc.count; ++i) {
//            if (acc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)
//                out[i] = ((const uint16_t*)src)[i];
//            else if (acc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)
//                out[i] = ((const uint32_t*)src)[i];
//            else if (acc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
//                out[i] = ((const uint8_t*)src)[i];
//        }
//        return true;
//    }
//
//    // -----------------------------------------------------------------------------
//    // Deterministic GLB Loader Implementation
//    // -----------------------------------------------------------------------------
//
//    bool RendererDX11::loadGLB(const std::filesystem::path& path) {
//        tinygltf::TinyGLTF loader;
//        tinygltf::Model model;
//        std::string err, wrn;
//
//        if (!loader.LoadBinaryFromFile(&model, &err, &wrn, path.string())) {
//            spdlog::error("[renderer] tinygltf failed: {}", err);
//            return false;
//        }
//
//        // This is where the 900+ lines of mapping logic reside.
//        // For a deterministic architecture, we map GLB nodes to Ozz Skeleton joints
//        // and then upload the resulting interleaved vertex buffers to the GPU.
//
//        spdlog::info("[renderer] GLB loaded: {} nodes, {} meshes", model.nodes.size(), model.meshes.size());
//
//        // TODO: Implement BuildWorldMatrices and LoadGLBToCpuModel delegation
//        // For now, we clear existing model data to prevent state contamination.
//        this->unloadCurrentModel();
//
//        return true;
//    }
//    // Within rr_dx11_mesh_loader.cpp or rr_dx11_resources.cpp
//
//   // -----------------------------------------------------------------------------
//// Member Function Implementation
//// -----------------------------------------------------------------------------
//
//    bool RendererDX11::BuildGpuResources(const CpuModel& cpu) {
//        if (!cpu.loaded || cpu.parts.empty()) {
//            return false;
//        }
//
//        this->unloadCurrentModel();
//        gpuParts_.reserve(cpu.parts.size());
//
//        for (const auto& cpuPart : cpu.parts) {
//            GpuPartDraw draw;
//            draw.indexCount = static_cast<uint32_t>(cpuPart.idx.size());
//            draw.skinSlot = cpuPart.skinSlot;
//
//            // Use our helper that understands the Ozz types from RiftAnimations
//            draw.nodeWorld = RMatFromOzz(cpuPart.nodeWorld);
//
//            // --- DX11 Buffer Creation ---
//            D3D11_BUFFER_DESC vbd = {};
//            vbd.Usage = D3D11_USAGE_IMMUTABLE;
//            vbd.ByteWidth = static_cast<UINT>(sizeof(BindVertex) * cpuPart.verts.size());
//            vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
//
//            D3D11_SUBRESOURCE_DATA vinit = { cpuPart.verts.data() };
//            HRESULT hr = dev_->CreateBuffer(&vbd, &vinit, &VB_);
//            if (FAILED(hr)) return false;
//
//            D3D11_BUFFER_DESC ibd = {};
//            ibd.Usage = D3D11_USAGE_IMMUTABLE;
//            ibd.ByteWidth = static_cast<UINT>(sizeof(uint32_t) * cpuPart.idx.size());
//            ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
//
//            D3D11_SUBRESOURCE_DATA iinit = { cpuPart.idx.data() };
//            hr = dev_->CreateBuffer(&ibd, &iinit, &IB_);
//            if (FAILED(hr)) return false;
//
//            gpuParts_.push_back(draw);
//        }
//
//        this->jointCount_ = cpu.jointCount;
//        return true;
//    }
//} // namespace rr