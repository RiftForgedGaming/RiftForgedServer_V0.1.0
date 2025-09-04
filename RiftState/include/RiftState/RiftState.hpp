#pragma once

#include "../../src/entities/entity/Entity.hpp"
#include "../../src/entities/entityID/EntityID.hpp"
#include <string>
#include <memory>
#include <functional>

namespace RF {
    template <typename T> class ComponentManager;
    class EntityManager;
}

namespace RF {

    struct PlayerCreateParams {
        ClientID   owner_id;
        std::string name;
        Transform  initial_transform;
    };

    struct MonsterCreateParams {
        ArchetypeID archetype_id;
        Transform   initial_transform;
        int32_t     level;
    };

    // Forward-declare components you already have in your tree:
    struct StatsComponent;     // must have at least: int32_t health; int32_t will;
    struct MovementComponent;
    struct PlayerComponent;
    struct MonsterComponent;

    class RiftState {
    public:
        RiftState();
        ~RiftState();

        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);
        void     destroy_entity(EntityID id);
        void     flush_destruction_queue();

        bool is_alive(EntityID id) const;

        bool get_transform(EntityID id, Transform& out_transform) const;
        bool set_transform(EntityID id, const Transform& transform);

        bool get_stats(EntityID id, StatsComponent& out_stats) const;
        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);

        // NEW: simple Will spend hook for abilities
        bool spend_will(EntityID id, int32_t amount);

        // --- ITERATION (header-only template) ---
        template <class Fn>
        void for_each_entity(Fn&& fn) {
            enumerate_entities(std::forward<Fn>(fn));
        }
        using DespawnCallback = std::function<void(EntityID)>;
        void set_on_despawn(DespawnCallback cb);

    private:
        void enumerate_entities(const std::function<void(EntityID)>& fn);

        struct Impl;
        std::unique_ptr<Impl> m_pimpl;
    };

} // namespace RF
