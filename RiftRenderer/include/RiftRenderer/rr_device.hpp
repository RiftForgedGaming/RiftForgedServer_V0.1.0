#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct AdapterInfo { char name[128]; bool hardware = true; };

    class RR_API Device {
    public:
        static Result Create(const WindowDesc&, Device** out);
        virtual void   Destroy() = 0;
        virtual void   Resize(uint32_t w, uint32_t h) = 0;
        virtual void   BeginFrame(float r, float g, float b, float a) = 0;
        virtual void   EndFrame() = 0;
        virtual Extent2D BackbufferSize() const = 0;
    protected:
        Device() = default; virtual ~Device() = default;
        RR_NO_COPY(Device);
    };

} // namespace rr
