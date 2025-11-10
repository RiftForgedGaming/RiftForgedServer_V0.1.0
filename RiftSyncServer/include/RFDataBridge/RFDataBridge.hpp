#pragma once
#include <string>
#include <unordered_map>
#include <optional>
#include <cstdint>

namespace RF {
    namespace Inv {
        struct ItemDef;
        class  ItemDefRegistry;
    }
}

namespace RFDataBridge {

    struct Config {
        std::string root = "data";   // folder that contains /particles, /bars, /elements, /components, …
    };

    // A tiny view over parsed datasets we care about server-side right now.
    struct Handle {
        // Map "particle id" (e.g. "SOL","VER","GLA","RIF","VOI","VAE","UMB") → ItemDefId generated from string
        std::unordered_map<std::string, uint32_t> particleToDef;
    };

    // Initialize registry from JSON data on disk (min: particles). 
    // Returns Handle with lookup maps you can use during runtime (e.g., kill → particle drop).
    bool InitFromData(const Config& cfg, RF::Inv::ItemDefRegistry& defs, Handle& out);

    // Convenience: look up the inventory ItemDefId for a particle tag (e.g. "SOL").
    // Returns nullopt if the particle doesn't exist in the loaded data set.
    std::optional<uint32_t> ParticleDefId(const Handle& h, const std::string& particleId);

    // Convenience: pick a random "core" particle among {SOL, VER, GLA, RIF}.
    std::string RandomCoreParticleTag();

    // Utility: stable 32-bit ID from a string (FNV1a). Safe to persist as "def id".
    uint32_t StableIdFromStr(const std::string& s);

} // namespace RFDataBridge
