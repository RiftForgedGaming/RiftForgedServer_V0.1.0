#pragma once

#include <string>
#include <utility>

#include "include/RiftAscension/AscensionCache.hpp" // brings AscensionTreePaths + AscensionCache

namespace RF::Ascension {

    // Convenience helper: baseDir like ".\\data\\ascension" or ".\\data\\ascension\\"
    AscensionTreePaths MakeAscensionTreePaths(std::string baseDir);

    // Canonical orchestration surface for the rest of the engine.
    // Today it wraps AscensionCache; later you can extend it (hot reload, filesystem watching, etc.)
    class AscensionTree final : public IDataSource {
    public:
        explicit AscensionTree(AscensionTreePaths paths);

        const AscensionTreeDef& GetTree(ClassId cls) const override;

        void Clear();
        void ReloadAll();

    private:
        AscensionCache cache_;
    };

} // namespace RF::Ascension
