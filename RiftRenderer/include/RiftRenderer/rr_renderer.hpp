#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct RendererDesc { WindowDesc window; };
    class Device; class FrameGraph; class Profiler; class CommandList;

    class RR_API Renderer {
    public:
        static Result Create(const RendererDesc&, Renderer** out);
        virtual void   Destroy() = 0;

        virtual Device* GetDevice() = 0;
        virtual FrameGraph* GetFrameGraph() = 0;
        virtual Profiler* GetProfiler() = 0;
        virtual CommandList* GetImmediate() = 0;
    protected:
        Renderer() = default; virtual ~Renderer() = default; RR_NO_COPY(Renderer);
    };

} // namespace rr
