#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"
#include <cstdint>

namespace rr {

    struct ShaderDesc {
        const void* bytecode = nullptr; size_t size = 0; ShaderStage stage = ShaderStage::VS;
    };

    class RR_API Shader {
    public:
        virtual void Destroy() = 0;
    protected: Shader() = default; virtual ~Shader() = default; RR_NO_COPY(Shader);
    };

    RR_API Result CreateShader(Device*, const ShaderDesc&, Shader** out);

    // Convenience: load .cso from disk (sync; fine for tools; games: bring your own FS)
    RR_API Result LoadCSO(Device*, const char* path, ShaderStage, Shader** out);

} // namespace rr
