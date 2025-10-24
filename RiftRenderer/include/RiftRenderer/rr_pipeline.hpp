#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    struct InputElement {
        const char* semantic; uint32_t semanticIndex; Format format; uint32_t slot; uint32_t alignedByteOffset; bool perInstance = false; uint32_t stepRate = 0;
    };
    struct InputLayoutDesc { const InputElement* elements; uint32_t count; }; // Optional; if null, reflect from VS

    class Shader;

    struct PipelineDesc {
        Shader* vs = nullptr; Shader* ps = nullptr;
        const InputLayoutDesc* input = nullptr; // null -> reflect from vs
        bool depthTest = true, depthWrite = true;
        Topology topology = Topology::Triangles;
    };

    class RR_API Pipeline {
    public:
        virtual void Destroy() = 0;
    protected: Pipeline() = default; virtual ~Pipeline() = default; RR_NO_COPY(Pipeline);
    };

    RR_API Result CreatePipeline(Device*, const PipelineDesc&, Pipeline** out);

} // namespace rr
