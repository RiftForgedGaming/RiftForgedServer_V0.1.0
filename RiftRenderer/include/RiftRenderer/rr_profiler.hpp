#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct GPUTimestamps { double tickToMs = 0.0; double frameGpuMs = 0.0; };

    class RR_API Profiler {
    public:
        virtual void Destroy() = 0;
        virtual void BeginFrame(CommandList*) = 0;     // insert disjoint+start
        virtual void EndFrame(CommandList*) = 0;       // insert end; resolve
        virtual bool Readback(GPUTimestamps& out) = 0; // non-blocking best-effort
    protected: Profiler() = default; virtual ~Profiler() = default; RR_NO_COPY(Profiler);
    };

    RR_API Result CreateProfiler(Device*, Profiler** out);

} // namespace rr
