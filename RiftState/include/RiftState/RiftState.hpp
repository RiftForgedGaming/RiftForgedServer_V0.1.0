// RiftState.hpp
#pragma once

#include "../../src/entities/entity/Entity.hpp"
#include "../../src/entities/entityID/EntityID.hpp" // Or wherever EntityID is now
#include <string>
#include <memory>
#include <functional> 

// Forward declare component managers to hide implementation details
namespace RF {
    template <typename T>
    class ComponentManager;
    class EntityManager;
}

namespace RF {

    // Use parameter structs for creation to keep the API clean and extensible
    struct PlayerCreateParams {
        ClientID owner_id;
        std::string name;
        Transform initial_transform;
    };

    struct MonsterCreateParams {
        ArchetypeID archetype_id;
        Transform initial_transform;
        int32_t level;
    };


    class RiftState {
    public:
        RiftState();
        ~RiftState();

        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);
        void destroy_entity(EntityID id);
        void flush_destruction_queue();

        bool is_alive(EntityID id) const;
        bool get_transform(EntityID id, Transform& out_transform) const;
        bool get_stats(EntityID id, StatsComponent& out_stats) const;

        bool set_transform(EntityID id, const Transform& transform);
        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);

        // --- ITERATION (header-only template) ---
        template <class Fn>
        void for_each_entity(Fn&& fn) {
            enumerate_entities(std::forward<Fn>(fn));   // forward to non-templated impl
        }

    private:
        // Non-templated enumerator implemented in .cpp (type-erased to avoid PIMPL/template clash)
        void enumerate_entities(const std::function<void(EntityID)>& fn);

        struct Impl;
        std::unique_ptr<Impl> m_pimpl;
    };

} // namespace RF