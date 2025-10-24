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

    enum class Format : uint32_t {
		Unknown = 0, RGBA8_UNORM, BGRA8_UNORM, D24S8, R32G32B32_FLOAT, R32G32_FLOAT, R32_FLOAT, R32_UINT, R32G32_UINT, R32G32G32G32_FLOAT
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
