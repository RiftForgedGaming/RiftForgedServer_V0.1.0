// RiftAscension/src/AscensionTree.cpp
#include "pch.h"
#include "../include/RiftAscension/AscensionTree.hpp"

namespace RF::Ascension {

    static std::string NormalizeDir(std::string baseDir)
    {
        if (baseDir.empty()) return baseDir;

        const char last = baseDir.back();
        if (last == '\\' || last == '/') return baseDir;

        baseDir.push_back('\\');
        return baseDir;
    }

    AscensionTreePaths MakeAscensionTreePaths(std::string baseDir)
    {
        baseDir = NormalizeDir(std::move(baseDir));

        AscensionTreePaths p{};
        p.solar = baseDir + "solar_ascension_tree_v1.json";
        p.glacial = baseDir + "glacial_ascension_tree_v1.json";
        p.verdant = baseDir + "verdant_ascension_tree_v1.json";
        p.rift = baseDir + "rift_ascension_tree_v1.json";
        return p;
    }

    AscensionTree::AscensionTree(AscensionTreePaths paths)
        : cache_(std::move(paths))
    {
        // If AscensionCache does NOT auto-load in its ctor, uncomment:
        // cache_.ReloadAll();
    }

    const AscensionTreeDef& AscensionTree::GetTree(ClassId cls) const
    {
        return cache_.GetTree(cls);
    }

    void AscensionTree::Clear()
    {
        cache_.Clear();
    }

    void AscensionTree::ReloadAll()
    {
        cache_.ReloadAll();
    }

} // namespace RF::Ascension
