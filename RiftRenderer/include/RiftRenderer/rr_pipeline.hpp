#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct InputLayoutDesc { const InputElement* elements; uint32_t count; }; // Optional; if null, reflect from VS

    class Shader;

    struct PipelineDesc {
        Shader* vs = nullptr;
        Shader* ps = nullptr;
        const InputElement* input = nullptr;  // explicit IL (preferred)
        uint32_t            inputCount = 0;   // NEW
        Topology topology = Topology::Triangles;
    };

    class RR_API Pipeline {
    public:
        virtual void Destroy() = 0;
    protected: Pipeline() = default; virtual ~Pipeline() = default; RR_NO_COPY(Pipeline);
    };

    RR_API Result CreatePipeline(Device*, const PipelineDesc&, Pipeline** out);

} // namespace rr
