#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct BufferDesc {
        BufferKind kind; Usage usage = Usage::Default; size_t byteSize = 0; uint32_t stride = 0; bool srv = false; bool uav = false;
        const void* initialData = nullptr;
    };
    class RR_API Buffer {
    public:
        virtual void Destroy() = 0;
        virtual Result Update(const void* data, size_t size, size_t offset = 0) = 0; // map/discard when Dynamic
        virtual Handle Native() const = 0; // backend pointer/id if needed
    protected: Buffer() = default; virtual ~Buffer() = default; RR_NO_COPY(Buffer);
    };

    RR_API Result CreateBuffer(Device*, const BufferDesc&, Buffer** out);

} // namespace rr
