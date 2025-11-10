#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"
#include <cstdint>

namespace rr {

    struct ShaderDesc {
        //const void* bytecode = nullptr; size_t size = 0; ShaderStage stage = ShaderStage::VS;
        const void* data = nullptr;
        size_t      size = 0;
        ShaderStage stage = ShaderStage::VS;
        enum class ShaderLang : uint32_t { Bytecode, GLSL, HLSL, MSL };
        ShaderLang  lang = ShaderLang::Bytecode;
        const char* entry = "main";          // used by GLSL/HLSL/MSL
        const char** defines = nullptr;      // optional null-terminated pairs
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
