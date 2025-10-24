// WIC_Load.cpp — minimal RGBA8 loader exposed as rr::WIC_Load_RGBA8
#include "pch.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>            // <-- bring in D3D11 types/macros
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#include <cstdint>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

#include "../../include/RiftRenderer/rr_types.hpp"
#include "../../include/RiftRenderer/rr_device.hpp"
#include "../../include/RiftRenderer/rr_texture.hpp"

// We'll call a factory implemented in the D3D11 backend TU:
namespace rr { RR_API Result CreateLinearWrapSampler(Device*, Sampler**); }

using Microsoft::WRL::ComPtr;

namespace rr {

    RR_API Result WIC_Load_RGBA8(Device* dev, const wchar_t* path, Texture2D** outTex, Sampler** outSamp) {
        if (!dev || !path) return Result::Invalid;

        // WIC decode → RGBA8
        ComPtr<IWICImagingFactory> fac;
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&fac));
        if (FAILED(hr)) return Result::Failed;

        ComPtr<IWICBitmapDecoder> dec;
        hr = fac->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &dec);
        if (FAILED(hr)) return Result::NotFound;

        ComPtr<IWICBitmapFrameDecode> frm;
        hr = dec->GetFrame(0, &frm);
        if (FAILED(hr)) return Result::Failed;

        UINT w = 0, h = 0;
        frm->GetSize(&w, &h);

        ComPtr<IWICFormatConverter> conv;
        hr = fac->CreateFormatConverter(&conv);
        if (FAILED(hr)) return Result::Failed;

        hr = conv->Initialize(frm.Get(), GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) return Result::Failed;

        std::vector<uint8_t> rgba((size_t)w * h * 4);
        hr = conv->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data());
        if (FAILED(hr)) return Result::Failed;

        // Create texture
        Texture2D* tex = nullptr;
        Texture2DDesc td;
        td.format = Format::RGBA8_UNORM;
        td.w = w; td.h = h; td.mips = 1;
        td.initialData = rgba.data();
        td.initialPitch = w * 4;
        if (CreateTexture2D(dev, td, &tex) != Result::Ok) return Result::Failed;

        // Create a sampler via the backend factory (correct runtime type for PS_Sampler)
        Sampler* smp = nullptr;
        if (outSamp) {
            if (CreateLinearWrapSampler(dev, &smp) != Result::Ok) { tex->Destroy(); return Result::Failed; }
        }

        if (outTex) *outTex = tex; else tex->Destroy();
        if (outSamp) *outSamp = smp; else if (smp) smp->Destroy();
        return Result::Ok;
    }

} // namespace rr
