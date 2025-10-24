#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct Texture2DDesc {
        Format format = Format::RGBA8_UNORM; uint32_t w = 1, h = 1; uint32_t mips = 1; Usage usage = Usage::Default; bool renderTarget = false; bool depth = false;
        const void* initialData = nullptr; size_t initialPitch = 0;
    };
    class RR_API Texture2D {
    public:
        virtual void Destroy() = 0;
        virtual Handle Native() const = 0;
    protected: Texture2D() = default; virtual ~Texture2D() = default; RR_NO_COPY(Texture2D);
    };

    RR_API Result CreateTexture2D(Device*, const Texture2DDesc&, Texture2D** out);

    class RR_API Sampler {
    public:
        virtual void Destroy() = 0;
    protected: Sampler() = default; virtual ~Sampler() = default; RR_NO_COPY(Sampler);
    };

} // namespace rr
