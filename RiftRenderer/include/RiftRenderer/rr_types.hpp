// File: rr_types.hpp
#pragma once
#include <cstdint>
#include <cstddef>

namespace rr {

    enum class Result : int32_t {
        Ok = 0, Failed = -1, Invalid = -2, NotFound = -3, Unsupported = -4
    };

    using Handle = uint64_t;

    struct Extent2D { uint32_t w = 0, h = 0; };
    struct Viewport { float x = 0, y = 0, w = 0, h = 0, minD = 0.0f, maxD = 1.0f; };

    // add formats you’ll need
    enum class Format : uint32_t {
        Unknown = 0,
        RGBA8_UNORM, BGRA8_UNORM, D24S8,
        R32G32B32_FLOAT, R32G32_FLOAT, R32_FLOAT,
        R16_UINT,                        // NEW (for 16-bit IB)
        R32_UINT,
        R16G16B16A16_UINT,               // NEW (for 16-bit joint indices)
        R32G32_UINT,
        R32G32B32A32_FLOAT,
        R32G32G32G32_FLOAT,
        R32G32B32A32_UINT                // NEW (if you keep 32-bit joints)
    };

    // explicit vertex layout element
    struct InputElement {
        const char* semantic;     // "POSITION","NORMAL","TEXCOORD","BLENDINDICES","BLENDWEIGHT"
        uint32_t    semanticIndex;// usually 0
        Format      format;       // see enum
        uint32_t    slot;         // VB slot
        uint32_t    offset;       // byte offset in vertex
    };


    enum class Topology : uint32_t {
        Triangles, Lines
    };

    enum class ShaderStage : uint32_t { VS, PS, CS };
    enum class Usage : uint32_t { Default, Dynamic, Immutable, Staging };
    enum class BufferKind : uint32_t { Vertex, Index, Constant, Structured };

    struct WindowDesc {
        void* hwnd = nullptr; uint32_t width = 1280, height = 720; bool vsync = true;
    };

} // namespace rr
