// ComponentManager.hpp
#pragma once
#include "../Entity/Entity.hpp"
#include "../EntityManager/EntityManager.hpp"

#include <vector>
#include <cstdint>   // uint32_t, UINT32_MAX
#include <utility>   // std::forward
#include <cassert>

namespace RF {

    template <typename T>
    class ComponentManager {
    public:
        // Adds a component for an entity, constructing it in place
        template<typename... Args>
        void add(EntityID id, Args&&... args);

        // Removes a component from an entity
        void remove(EntityID id);

        // Gets a pointer to an entity's component, or nullptr if it doesn't have one
        T* get(EntityID id);
        const T* get(EntityID id) const;

        // Iterate through all components and their owning EntityIDs
        template <class Fn>
        void forEach(Fn&& fn);

        template <class Fn>
        void forEach(Fn&& fn) const;

    private:
        // Dense storage for components (cache-friendly)
        std::vector<T> m_components;                // <-- fixed :: instead of .
        // Dense index -> owner EntityID
        std::vector<EntityID> m_denseToEntityID;
        // Sparse set: Entity index -> dense index (or UINT32_MAX if none)
        std::vector<uint32_t> m_sparse;

        // Helper to get (and grow) the dense index slot for an EntityID
        uint32_t* getDenseIndex(EntityID id);
        const uint32_t* getDenseIndex(EntityID id) const;
    };

    // --- Implementation ---

    template<typename T>
    inline uint32_t* ComponentManager<T>::getDenseIndex(EntityID id) {
        const uint32_t sparse_idx = id.index();
        if (sparse_idx >= m_sparse.size()) {
            m_sparse.resize(sparse_idx + 1, UINT32_MAX);
        }
        return &m_sparse[sparse_idx];
    }

    template<typename T>
    inline const uint32_t* ComponentManager<T>::getDenseIndex(EntityID id) const {
        const uint32_t sparse_idx = id.index();
        if (sparse_idx >= m_sparse.size()) return nullptr;
        return &m_sparse[sparse_idx];
    }

    template<typename T>
    template<typename ...Args>
    inline void ComponentManager<T>::add(EntityID id, Args&& ...args) {
        assert(id.valid() && "Cannot add component to invalid EntityID");

        uint32_t* p_dense_idx = getDenseIndex(id);

        // Already has a component? Overwrite in place
        if (*p_dense_idx != UINT32_MAX) {
            m_components[*p_dense_idx] = T{ std::forward<Args>(args)... };
            m_denseToEntityID[*p_dense_idx] = id; // keep mapping consistent
            return;
        }

        // New component: push to back of dense array
        const uint32_t new_dense_idx = static_cast<uint32_t>(m_components.size());
        m_components.emplace_back(std::forward<Args>(args)...);
        m_denseToEntityID.push_back(id);
        *p_dense_idx = new_dense_idx;
    }

    template<typename T>
    inline void ComponentManager<T>::remove(EntityID id) {
        if (!id.valid()) return;

        uint32_t* p_dead_dense_idx = getDenseIndex(id);
        if (*p_dead_dense_idx == UINT32_MAX) return; // none attached

        const uint32_t dead_dense_idx = *p_dead_dense_idx;
        const uint32_t back_dense_idx = static_cast<uint32_t>(m_components.size() - 1);

        if (dead_dense_idx != back_dense_idx) {
            // Move last element into the hole (swap-and-pop pattern)
            m_components[dead_dense_idx] = std::move(m_components[back_dense_idx]);
            m_denseToEntityID[dead_dense_idx] = m_denseToEntityID[back_dense_idx];

            // Update sparse mapping for the moved entity
            const EntityID moved_entity = m_denseToEntityID[dead_dense_idx];
            uint32_t* moved_sparse = getDenseIndex(moved_entity);
            *moved_sparse = dead_dense_idx;
        }

        // Pop old tail
        m_components.pop_back();
        m_denseToEntityID.pop_back();

        // Mark removed slot as empty
        *p_dead_dense_idx = UINT32_MAX;
    }

    template<typename T>
    inline T* ComponentManager<T>::get(EntityID id) {
        if (!id.valid()) return nullptr;
        const uint32_t* p_dense_idx = getDenseIndex(id);
        if (!p_dense_idx || *p_dense_idx == UINT32_MAX) return nullptr;

        const uint32_t dense_idx = *p_dense_idx;
        assert(dense_idx < m_components.size());
        assert(m_denseToEntityID[dense_idx] == id && "EntityID mismatch in component manager!");
        return &m_components[dense_idx];
    }

    template<typename T>
    inline const T* ComponentManager<T>::get(EntityID id) const {
        return const_cast<ComponentManager<T>*>(this)->get(id);
    }

    template<typename T>
    template<class Fn>
    inline void ComponentManager<T>::forEach(Fn&& fn) {
        for (size_t i = 0; i < m_components.size(); ++i) {
            fn(m_denseToEntityID[i], m_components[i]);
        }
    }

    template<typename T>
    template<class Fn>
    inline void ComponentManager<T>::forEach(Fn&& fn) const {
        for (size_t i = 0; i < m_components.size(); ++i) {
            fn(m_denseToEntityID[i], m_components[i]);
        }
    }

} // namespace RF
