#pragma once
#include "rr_api.hpp"

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace rr {
    class Device;
    namespace d3d11 {
        // Internal helpers to fetch native D3D11 objects from rr::Device.
        RR_API ID3D11Device* GetDevice(Device* d);
        RR_API ID3D11DeviceContext* GetContext(Device* d);
    }
}
