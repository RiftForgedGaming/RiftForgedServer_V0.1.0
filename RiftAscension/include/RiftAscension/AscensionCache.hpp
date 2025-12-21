#pragma once

#include <array>
#include <string>

#include "include/RiftAscension/IDataSource.hpp"
#include "include/RiftShared/Ascension/AscensionTypes.hpp"
#include "include/RiftShared/Ascension/AscensionEnums.hpp"

namespace RF::Ascension {

    struct AscensionTreePaths {
        std::string solar;
        std::string glacial;
        std::string verdant;
        std::string rift;
    };

    class AscensionCache final : public IDataSource {
    public:
        explicit AscensionCache(AscensionTreePaths paths);

        const AscensionTreeDef& GetTree(ClassId cls) const override;

        void Clear();      // drops loaded trees (dev hot-reload scenarios)
        void ReloadAll();  // re-parse all trees from disk (strong exception safety)

    private:
        static int ClassIndexOrThrow(ClassId cls);
        const std::string& PathForOrThrow(ClassId cls) const;

        static void ValidatePathsOrThrow_(const AscensionTreePaths& paths);

        static AscensionTreeDef LoadOneFromPathOrThrow_(ClassId expectedCls, const std::string& path);

        void LoadAllOrThrow_(
            std::array<AscensionTreeDef, 4>& outTrees,
            std::array<bool, 4>& outLoaded) const;

        AscensionTreePaths paths_{};
        std::array<AscensionTreeDef, 4> trees_{};
        std::array<bool, 4> loaded_{ false, false, false, false };
    };

} // namespace RF::Ascension
