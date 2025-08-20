#pragma once
#include <memory>
#include "IRiftPhysics.hpp"

// Export helper (safe for static lib or DLL)
#if defined(_WIN32) && defined(RIFTPHYS_DLL)
#ifdef RIFTPHYS_BUILD
#define RIFTPHYS_API __declspec(dllexport)
#else
#define RIFTPHYS_API __declspec(dllimport)
#endif
#else
#define RIFTPHYS_API
#endif

namespace RiftPhys {
    // Keep the exact signature your server expects.
    RIFTPHYS_API std::unique_ptr<IRiftPhysics> CreateRiftPhysics(bool topDown);
}
