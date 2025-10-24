// Ensure this TU exports the symbol when building the DLL

#if defined(_WIN32) && !defined(RIFTNET_STATIC) && !defined(RIFTNET_API_EXPORTS)
#define RIFTNET_API_EXPORTS 1
#endif
#include "../../include/RiftNet/riftnet_c.h"

// Definition MUST match the header's signature (no noexcept here)
extern "C" RIFTNET_API uint32_t RIFTNET_CALL rift_get_abi_version(void) {
    return RIFTNET_ABI_VERSION;
}
