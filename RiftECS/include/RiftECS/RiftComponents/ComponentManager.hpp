// RiftECS/include/RiftECS/RiftComponents/ComponentManager.hpp  

#pragma once
#include <vector>
#include <cstdint>
#include <utility>
#include <cassert>
#include "include/RiftShared/Ids.hpp"

namespace RF::ECS {

    template <typename T>
    class ComponentManager {
    public:
        template<typename... Args>
        void add(RF::EntityID id, Args&&... args);

        void remove(RF::EntityID id);

        T* get(RF::EntityID id);
        const T* get(RF::EntityID id) const;

        template <class Fn>
        void forEach(Fn&& fn);

        template <class Fn>
        void forEach(Fn&& fn) const;

    private:
        std::vector<T>            comps_;
        std::vector<RF::EntityID> denseToEntity_;
        std::vector<uint32_t>     sparseToDense_;
        std::vector<RF::EntityID> sparseOwner_;   // <-- generation check

        void ensureSparse(uint32_t idx);
    };

    template<typename T>
    inline void ComponentManager<T>::ensureSparse(uint32_t idx) {
        if (idx >= sparseToDense_.size()) {
            sparseToDense_.resize(idx + 1, UINT32_MAX);
            sparseOwner_.resize(idx + 1, RF::kInvalidEID);
        }
    }

    template<typename T>
    template<typename... Args>
    inline void ComponentManager<T>::add(RF::EntityID id, Args&&... args) {
        assert(id.valid());
        const uint32_t i = id.index();
        ensureSparse(i);

        uint32_t& di = sparseToDense_[i];

        if (di != UINT32_MAX && sparseOwner_[i] == id) {
            comps_[di] = T{ std::forward<Args>(args)... };
            denseToEntity_[di] = id;
            return;
        }

        // if slot existed but belonged to an older gen, treat as empty
        if (di != UINT32_MAX && sparseOwner_[i] != id) {
            di = UINT32_MAX;
        }

        const uint32_t newDi = (uint32_t)comps_.size();
        comps_.emplace_back(std::forward<Args>(args)...);
        denseToEntity_.push_back(id);

        di = newDi;
        sparseOwner_[i] = id;
    }

    template<typename T>
    inline void ComponentManager<T>::remove(RF::EntityID id) {
        if (!id.valid()) return;
        const uint32_t i = id.index();
        if (i >= sparseToDense_.size()) return;

        uint32_t& di = sparseToDense_[i];
        if (di == UINT32_MAX) return;
        if (sparseOwner_[i] != id) return; // wrong generation

        const uint32_t dead = di;
        const uint32_t back = (uint32_t)comps_.size() - 1;

        if (dead != back) {
            comps_[dead] = std::move(comps_[back]);
            denseToEntity_[dead] = denseToEntity_[back];

            const RF::EntityID moved = denseToEntity_[dead];
            const uint32_t mi = moved.index();

            // moved entity must own its sparse slot
            assert(mi < sparseToDense_.size());
            sparseToDense_[mi] = dead;
            sparseOwner_[mi] = moved;
        }

        comps_.pop_back();
        denseToEntity_.pop_back();

        di = UINT32_MAX;
        sparseOwner_[i] = RF::kInvalidEID;
    }

    template<typename T>
    inline T* ComponentManager<T>::get(RF::EntityID id) {
        if (!id.valid()) return nullptr;
        const uint32_t i = id.index();
        if (i >= sparseToDense_.size()) return nullptr;
        const uint32_t di = sparseToDense_[i];
        if (di == UINT32_MAX) return nullptr;
        if (sparseOwner_[i] != id) return nullptr;
        return &comps_[di];
    }

    template<typename T>
    inline const T* ComponentManager<T>::get(RF::EntityID id) const {
        return const_cast<ComponentManager<T>*>(this)->get(id);
    }

    template<typename T>
    template<class Fn>
    inline void ComponentManager<T>::forEach(Fn&& fn) {
        for (size_t n = 0; n < comps_.size(); ++n) fn(denseToEntity_[n], comps_[n]);
    }

    template<typename T>
    template<class Fn>
    inline void ComponentManager<T>::forEach(Fn&& fn) const {
        for (size_t n = 0; n < comps_.size(); ++n) fn(denseToEntity_[n], comps_[n]);
    }

} // namespace RF::ECS
