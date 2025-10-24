#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    class Buffer; class Texture2D; class Pipeline; class Sampler;

    class RR_API CommandList {
    public:
        virtual void Destroy() = 0;

        virtual void SetPipeline(Pipeline*) = 0;
        virtual void SetViewport(const Viewport&) = 0;

        virtual void BindVertexBuffer(Buffer*, uint32_t slot = 0, uint32_t offset = 0) = 0;
        virtual void BindIndexBuffer(Buffer*, Format indexFmt) = 0;

        virtual void VS_Const(uint32_t slot, Buffer*) = 0;
        virtual void PS_Const(uint32_t slot, Buffer*) = 0;

        virtual void VS_SRV(uint32_t slot, Buffer* structuredOrTexSRV) = 0;
        virtual void PS_SRV(uint32_t slot, Texture2D*) = 0;

        virtual void PS_Sampler(uint32_t slot, Sampler*) = 0;

        virtual void DrawIndexed(uint32_t indexCount, uint32_t startIndex = 0, int32_t baseVertex = 0) = 0;

        virtual void Begin() = 0;
        virtual void End() = 0;
    protected: CommandList() = default; virtual ~CommandList() = default; RR_NO_COPY(CommandList);
    };

    RR_API Result CreateCommandList(Device*, CommandList** out);

} // namespace rr
