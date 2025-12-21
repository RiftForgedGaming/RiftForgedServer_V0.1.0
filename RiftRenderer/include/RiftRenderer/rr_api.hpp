#pragma once
#include <cstdint>
#include <memory>

#if defined(RR_STATIC)
#define RR_API
#elif defined(_WIN32)
#if defined(RR_BUILD)
#define RR_API __declspec(dllexport)
#else
#define RR_API __declspec(dllimport)
#endif
#else
#define RR_API
#endif

#define RR_NO_COPY(cls) cls(const cls&) = delete; cls& operator=(const cls&) = delete

namespace rr {

    enum class Backend : std::uint8_t {
        DX11 = 1,
    };

    struct InitDesc {
        void* nativeWindow = nullptr; // HWND on Windows
        int   width = 0;
        int   height = 0;
        bool  vsync = true;
    };

    // Opaque "native" handles for legacy passes that still need DX11 pointers.
    struct NativeHandles {
        void* device = nullptr; // ID3D11Device*
        void* context = nullptr; // ID3D11DeviceContext*
        void* swap = nullptr; // IDXGISwapChain*
        void* rtv = nullptr; // ID3D11RenderTargetView*
        void* dsv = nullptr; // ID3D11DepthStencilView*
    };

    class RR_API IRenderer {
    public:
        virtual ~IRenderer() = default;

        virtual bool init(const InitDesc& init) = 0;
        virtual void resize(int w, int h) = 0;

        // Explicit clear — no guessing.
        virtual void beginFrame(const float clearRGBA[4]) = 0;
        virtual void endFrame() = 0;

        virtual bool getNativeHandles(NativeHandles& out) const = 0;
    };

    // C-style factory so DLL/static builds behave predictably.
    RR_API IRenderer* rrCreateRenderer(Backend backend);
    RR_API void       rrDestroyRenderer(IRenderer* r);

    struct RendererDeleter {
        void operator()(IRenderer* r) const noexcept { rrDestroyRenderer(r); }
    };

    using RendererPtr = std::unique_ptr<IRenderer, RendererDeleter>;

    inline RendererPtr CreateRenderer(Backend backend) {
        return RendererPtr(rrCreateRenderer(backend));
    }

} // namespace rr
