#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct PassHandle { uint32_t id = 0; };

    class RR_API FrameGraph {
    public:
        virtual void Destroy() = 0;

        using ExecuteFn = void(*)(CommandList*, void* user);
        virtual PassHandle AddPass(const char* name, ExecuteFn fn, void* user) = 0;

        virtual void Compile() = 0;  // validate resources
        virtual void Execute() = 0;  // records & submits to device immediate context
    protected: FrameGraph() = default; virtual ~FrameGraph() = default; RR_NO_COPY(FrameGraph);
    };

    RR_API Result CreateFrameGraph(Device*, FrameGraph** out);

} // namespace rr
