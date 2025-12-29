// File: RiftECS/include/RiftECS/RiftRegistry/Registry.hpp
#pragma once

#include <cstdint>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/EntityMeta.hpp"

#include "include/RiftECS/RiftEntity/EntityManager.hpp"
#include "include/RiftECS/RiftComponents/ComponentManager.hpp"
#include "include/RiftECS/RiftComponents/Components.hpp"

namespace RF::ECS {

    class Registry {
    public:
        Registry();
        ~Registry();

        // ---------------- Entity lifecycle ----------------
        RF::EntityID create(RF::ArchetypeID arche,
            RF::ClientID owner,
            uint32_t flags,
            uint16_t team = 0);

        void destroy(RF::EntityID id);     // queues destroy
        void flush_destroy();              // executes queued destroy
        void cleanup_owner(RF::ClientID owner);

        bool alive(RF::EntityID id) const;

        // ---------------- Meta access ----------------
        RF::EntityMeta* meta(RF::EntityID id) { return entities_.get(id); }
        const RF::EntityMeta* meta(RF::EntityID id) const { return entities_.get(id); }

        template <class Fn>
        void for_each_entity(Fn&& fn) {
            entities_.forEach([&](RF::EntityMeta& m) { fn(m); });
        }

        // ---------------- Component API ----------------
        template<typename T, typename... Args>
        T& emplace(RF::EntityID id, Args&&... args) {
            auto& store = store_<T>();
            store.add(id, std::forward<Args>(args)...);
            return *store.get(id);
        }

        template<typename T>
        void remove(RF::EntityID id) {
            store_<T>().remove(id);
        }

        template<typename T>
        T* get(RF::EntityID id) {
            return store_<T>().get(id);
        }

        template<typename T>
        const T* get(RF::EntityID id) const {
            return store_<T>().get(id);
        }

        template<typename T>
        bool has(RF::EntityID id) const {
            return store_<T>().get(id) != nullptr;
        }

        template<typename T, class Fn>
        void for_each(Fn&& fn) {
            store_<T>().forEach(std::forward<Fn>(fn));
        }

        template<typename T, class Fn>
        void for_each(Fn&& fn) const {
            store_<T>().forEach(std::forward<Fn>(fn));
        }

        // Manual nuke (also called automatically on despawn)
        void purge_all(RF::EntityID id);

        // If you ever want direct access:
        EntityManager& entity_manager() { return entities_; }
        const EntityManager& entity_manager() const { return entities_; }

    private:
        EntityManager entities_;

        // ---------------- Component stores ----------------
        ComponentManager<TransformComponent> transforms_;
        ComponentManager<ParentComponent> parents_;
        ComponentManager<LocalTransformComponent> localTransforms_;
        ComponentManager<AnchorComponent> anchors_;

        ComponentManager<PhysicsHandleComponent> physHandles_;
        ComponentManager<PhysicsBodyComponent> physBodies_;
        ComponentManager<ColliderComponent> colliders_;

        ComponentManager<StatsComponent> stats_;
        ComponentManager<StatusComponent> status_;
        ComponentManager<ModifierComponent> modifiers_;
        ComponentManager<MovementComponent> movement_;
        ComponentManager<AnimationComponent> animation_;
        ComponentManager<AbilityLoadoutComponent> abilityLoadouts_;

        ComponentManager<ProgressionComponent> progression_;
        ComponentManager<PlayerComponent> players_;
        ComponentManager<AscensionComponent> ascension_;
        ComponentManager<InventoryComponent> inventories_;
        ComponentManager<CombatComponent> combatants_;

        ComponentManager<ProjectileBallisticComponent> projBallistic_;
        ComponentManager<ProjectileHitscanComponent>   projHitscan_;

        ComponentManager<ShimmerWalletComponent> shimmerWallet_;
        ComponentManager<ParticleWalletComponent> particleWallet_;
        ComponentManager<EventWalletComponent> eventWallet_;

        ComponentManager<MonsterComponent> monsters_;
        ComponentManager<BossComponent> bosses_;
        ComponentManager<VaelithComponent> vaelith_;

        ComponentManager<ReplicationComponent> replication_;
        ComponentManager<DirtyComponent> dirty_;

        // ---------------- Store routing ----------------
        template<typename T> ComponentManager<T>& store_();
        template<typename T> const ComponentManager<T>& store_() const;
    };

    // =========================================================================
    // Store routing specializations (ONE place to update when adding components)
    // =========================================================================

#define RF_ECS_STORE_SPEC(T, member) \
        template<> inline ComponentManager<T>& Registry::store_<T>() { return member; } \
        template<> inline const ComponentManager<T>& Registry::store_<T>() const { return member; }

    RF_ECS_STORE_SPEC(TransformComponent, transforms_)
        RF_ECS_STORE_SPEC(ParentComponent, parents_)
        RF_ECS_STORE_SPEC(LocalTransformComponent, localTransforms_)
        RF_ECS_STORE_SPEC(AnchorComponent, anchors_)

        RF_ECS_STORE_SPEC(PhysicsHandleComponent, physHandles_)
        RF_ECS_STORE_SPEC(PhysicsBodyComponent, physBodies_)
        RF_ECS_STORE_SPEC(ColliderComponent, colliders_)
        RF_ECS_STORE_SPEC(CombatComponent, combatants_)

        RF_ECS_STORE_SPEC(StatsComponent, stats_)

        RF_ECS_STORE_SPEC(StatusComponent, status_)

        RF_ECS_STORE_SPEC(ModifierComponent, modifiers_)
        RF_ECS_STORE_SPEC(MovementComponent, movement_)
        RF_ECS_STORE_SPEC(AnimationComponent, animation_)

        RF_ECS_STORE_SPEC(ProgressionComponent, progression_)
        RF_ECS_STORE_SPEC(PlayerComponent, players_)
        RF_ECS_STORE_SPEC(AscensionComponent, ascension_)

        RF_ECS_STORE_SPEC(ProjectileBallisticComponent, projBallistic_)
        RF_ECS_STORE_SPEC(ProjectileHitscanComponent, projHitscan_)

        RF_ECS_STORE_SPEC(ShimmerWalletComponent, shimmerWallet_)
        RF_ECS_STORE_SPEC(ParticleWalletComponent, particleWallet_)
        RF_ECS_STORE_SPEC(EventWalletComponent, eventWallet_)

        RF_ECS_STORE_SPEC(MonsterComponent, monsters_)
        RF_ECS_STORE_SPEC(BossComponent, bosses_)
        RF_ECS_STORE_SPEC(VaelithComponent, vaelith_)

        RF_ECS_STORE_SPEC(ReplicationComponent, replication_)
        RF_ECS_STORE_SPEC(DirtyComponent, dirty_)
        RF_ECS_STORE_SPEC(InventoryComponent, inventories_)
        RF_ECS_STORE_SPEC(AbilityLoadoutComponent, abilityLoadouts_)
#undef RF_ECS_STORE_SPEC

} // namespace RF::ECS
