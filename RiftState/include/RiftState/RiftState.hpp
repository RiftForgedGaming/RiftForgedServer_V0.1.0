// File: RiftState.hpp
#pragma once

#include "include/RiftShared/Entity.hpp"
#include "include/RiftShared/Ids.hpp"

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
    struct ProjectileBallistic;
	struct ProjectileHitscan;
    struct ShimmerWalletComponent;
    struct ParticleWalletComponent;
    struct StatusComponent;

    class RiftState {
    public:
        RiftState();
        ~RiftState();
        // ---- Progression accessors (you already added) ----
        bool get_player_component(EntityID id, PlayerComponent& out) const;
        bool get_progression(EntityID id, Progression& out) const;
        bool set_progression(EntityID id, const Progression& pr);
        bool is_entity_valid(EntityID id) const;
        void queue_entity_destroy(EntityID id);
        // ---- XP helpers ----
        struct LevelUpResult {
            bool classLeveled{ false };
            bool resonanceLeveled{ false };
            Progression after{};
        };
        bool get_ascension(EntityID id, AscensionComponent& out) const;
        bool set_ascension(EntityID id, const AscensionComponent& asc);

        // optional: direct pointer for systems that want to mutate in place
        AscensionComponent* get_ascension_mut(EntityID id);

        bool grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);
        bool grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);

        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);
        void     destroy_entity(EntityID id);
        void     flush_destruction_queue();


        bool get_transform(EntityID id, Transform& out_transform) const;
        bool set_transform(EntityID id, const Transform& transform);

        bool get_stats(EntityID id, StatsComponent& out_stats) const;
        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);
        bool spend_will(EntityID id, int32_t amount);
        bool heal(EntityID target, int32_t amount);
        bool add_will(EntityID id, int32_t amount);

        bool set_stats(EntityID id, const StatsComponent& stats);

        bool add_modifiers(EntityID, const ModifierComponent& stats);

        bool get_status_component(EntityID id, StatusComponent& out) const;
        bool set_status_component(EntityID id, const StatusComponent& sc);


        // --- ITERATION (header-only template) ---
        template <class Fn>
        void for_each_entity(Fn&& fn) {
            enumerate_entities(std::forward<Fn>(fn));
        }
        using DespawnCallback = std::function<void(EntityID)>;
        void set_on_despawn(DespawnCallback cb);
        bool set_health_will(EntityID id, int32_t newHealth, int32_t newWill);

    private:
        void enumerate_entities(const std::function<void(EntityID)>& fn);

        struct Impl;
        std::unique_ptr<Impl> m_pimpl;
    };

} // namespace RF
