#pragma once
#include "rr_api.hpp"

namespace rr { class Device; }

namespace rr::gl {
    // Optional: expose native GL context/FBO if you ever need it for external tools.
    struct NativeGL {
        void* ctx = nullptr;   // SDL_GLContext or platform handle
        unsigned defaultFBO = 0; // backbuffer FBO (0 for default)
    };

    // Return false if backend isn't GL
    RR_API bool GetNative(Device* dev, NativeGL& out);
}
