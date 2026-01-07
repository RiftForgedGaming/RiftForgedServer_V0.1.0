#include "pch.h"

#include "include/RiftAscension/AscensionCache.hpp"
#include "include/RiftAscension/AscensionJson.hpp" // LoadTreeFromFile

#include <stdexcept>
#include <utility>
#include <memory> // Required for std::unique_ptr

namespace RF::Ascension {

    int AscensionCache::ClassIndexOrThrow(ClassId cls)
    {
        switch (cls)
        {
        case ClassId::Solar:   return 0;
        case ClassId::Glacial: return 1;
        case ClassId::Verdant: return 2;
        case ClassId::Rift:    return 3;
        default: break;
        }
        throw std::runtime_error("AscensionCache: invalid ClassId (None/out of range)");
    }

    const std::string& AscensionCache::PathForOrThrow(ClassId cls) const
    {
        switch (cls)
        {
        case ClassId::Solar:   return paths_.solar;
        case ClassId::Glacial: return paths_.glacial;
        case ClassId::Verdant: return paths_.verdant;
        case ClassId::Rift:    return paths_.rift;
        default: break;
        }
        throw std::runtime_error("AscensionCache: invalid ClassId for path lookup");
    }

    void AscensionCache::ValidatePathsOrThrow_(const AscensionTreePaths& paths)
    {
        if (paths.solar.empty())   throw std::runtime_error("AscensionCache: missing JSON path for Solar");
        if (paths.glacial.empty()) throw std::runtime_error("AscensionCache: missing JSON path for Glacial");
        if (paths.verdant.empty()) throw std::runtime_error("AscensionCache: missing JSON path for Verdant");
        if (paths.rift.empty())    throw std::runtime_error("AscensionCache: missing JSON path for Rift");
    }

    // Refactored to return unique_ptr to move heavy data to the HEAP
    std::unique_ptr<AscensionTreeDef> AscensionCache::LoadOneFromPathOrThrow_(ClassId expectedCls, const std::string& path)
    {
        if (path.empty())
            throw std::runtime_error("AscensionCache: missing JSON path");

        // LoadTreeFromFile already returns a unique_ptr. Just take ownership.
        std::unique_ptr<AscensionTreeDef> def = LoadTreeFromFile(path);

        if (def->cls != expectedCls)
            throw std::runtime_error("AscensionCache: loaded tree class mismatch for path: " + path);

        return def;
    }

    void AscensionCache::LoadAllOrThrow_(
        std::array<std::unique_ptr<AscensionTreeDef>, 4>& outTrees,
        std::array<bool, 4>& outLoaded) const
    {
        outLoaded = { false, false, false, false };

        // Fixed order => deterministic load order / deterministic failure point.
        // Stack usage here is now minimal (just pointers)
        {
            const int idx = ClassIndexOrThrow(ClassId::Solar);
            outTrees[idx] = LoadOneFromPathOrThrow_(ClassId::Solar, PathForOrThrow(ClassId::Solar));
            outLoaded[idx] = true;
        }
        {
            const int idx = ClassIndexOrThrow(ClassId::Glacial);
            outTrees[idx] = LoadOneFromPathOrThrow_(ClassId::Glacial, PathForOrThrow(ClassId::Glacial));
            outLoaded[idx] = true;
        }
        {
            const int idx = ClassIndexOrThrow(ClassId::Verdant);
            outTrees[idx] = LoadOneFromPathOrThrow_(ClassId::Verdant, PathForOrThrow(ClassId::Verdant));
            outLoaded[idx] = true;
        }
        {
            const int idx = ClassIndexOrThrow(ClassId::Rift);
            outTrees[idx] = LoadOneFromPathOrThrow_(ClassId::Rift, PathForOrThrow(ClassId::Rift));
            outLoaded[idx] = true;
        }
    }

    AscensionCache::AscensionCache(AscensionTreePaths paths)
        : paths_(std::move(paths))
    {
        ValidatePathsOrThrow_(paths_);

        // The temporary array now holds pointers, avoiding stack overflow
        std::array<std::unique_ptr<AscensionTreeDef>, 4> newTrees{};
        std::array<bool, 4> newLoaded{ false, false, false, false };

        LoadAllOrThrow_(newTrees, newLoaded);

        trees_ = std::move(newTrees);
        loaded_ = newLoaded;
    }

    const AscensionTreeDef& AscensionCache::GetTree(ClassId cls) const
    {
        const int idx = ClassIndexOrThrow(cls);
        if (!loaded_[idx] || !trees_[idx])
            throw std::runtime_error("AscensionCache: tree not loaded (was cache cleared?)");

        return *trees_[idx];
    }

    void AscensionCache::Clear()
    {
        loaded_ = { false, false, false, false };
        // Resetting the pointers safely deallocates the heap memory
        for (auto& t : trees_) {
            t.reset();
        }
    }

    void AscensionCache::ReloadAll()
    {
        ValidatePathsOrThrow_(paths_);

        // Load into temporaries first (strong exception safety).
        // If an exception occurs during LoadAllOrThrow_, trees_ remains untouched.
        std::array<std::unique_ptr<AscensionTreeDef>, 4> newTrees{};
        std::array<bool, 4> newLoaded{ false, false, false, false };

        LoadAllOrThrow_(newTrees, newLoaded);

        // Commit only after all loads succeed.
        trees_ = std::move(newTrees);
        loaded_ = newLoaded;
    }

} // namespace RF::Ascension