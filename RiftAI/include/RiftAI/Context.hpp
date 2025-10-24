#pragma once
#include "include/riftapi/RiftAPI.hpp"

namespace RiftAI {
    struct Ctx {
        RiftAPI::API& api;
        //RiftAPI::TickCtx tick;
    };
}
