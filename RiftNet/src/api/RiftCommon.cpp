// File: RiftNet/src/api/RiftCommon.cpp
#include "pch.h"
#include "include/RiftNet/RiftCommon.hpp"

#include <vector>
#include <cstdint>

extern "C" void rift_packet_release(void* owned_handle)
{
    if (!owned_handle) return;

    // owned_handle is created as: new std::vector<uint8_t>(data, data + size)
    // in RiftClient.cpp / RiftServer.cpp, so we must delete that exact type.
    delete reinterpret_cast<std::vector<std::uint8_t>*>(owned_handle);
}
