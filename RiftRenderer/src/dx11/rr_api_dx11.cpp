#include "include/RiftRenderer/rr_api.hpp"
#include "include/RiftRenderer/rr_dx11.hpp"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace rr {

    namespace {
        class Dx11Renderer final : public IRenderer {
        public:
            Dx11Renderer() = default;
            ~Dx11Renderer() override = default;

            bool init(const InitDesc& init) override {
                InitDX11 dx{};
                dx.nativeWindow = init.nativeWindow;   // pass-through (HWND on Windows)
                dx.width = init.width;
                dx.height = init.height;
                dx.vsync = true; // or init.vsync if you have it
                return impl_.init(dx);
            }


            void resize(int w, int h) override {
                impl_.resize(w, h);
            }

            void beginFrame(const float clearRGBA[4]) override {
                impl_.beginFrame(clearRGBA);
            }

            void endFrame() override {
                impl_.endFrame();
            }

            bool getNativeHandles(NativeHandles& out) const override {
                DxHandles dxh{};
                if (!impl_.getDxHandles(dxh)) return false;

                out.device = dxh.dev;
                out.context = dxh.ctx;
                out.swap = dxh.swap;
                out.rtv = dxh.rtv;
                out.dsv = dxh.dsv;
                return true;
            }

        private:
            RendererDX11 impl_;
            RR_NO_COPY(Dx11Renderer);
        };
    } // namespace

    IRenderer* rrCreateRenderer(Backend backend) {
        switch (backend) {
        case Backend::DX11:
            return new Dx11Renderer();
        default:
            return nullptr;
        }
    }

    void rrDestroyRenderer(IRenderer* r) {
        delete r;
    }

} // namespace rr
