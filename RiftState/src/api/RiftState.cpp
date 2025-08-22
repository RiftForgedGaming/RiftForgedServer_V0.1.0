// RiftState.cpp
#include "pch.h"
#include "../../include/RiftState/RiftState.hpp"

// C / C++
#include <cstring> // strncpy_s
#include <functional>
#include <algorithm>

// Include all the low-level systems here
#include "../../src/entities/EntityManager/EntityManager.hpp"   // The original EntityManager
#include "../../src/entities/ComponentManager/ComponentManager.hpp"
#include "../../src/entities/Entity/Entity.hpp"

namespace RF {

    // The implementation struct hides all our managers
    struct RiftState::Impl {
        std::unique_ptr<EntityManager> entityManager;
        ComponentManager<Transform> transforms;
        std::vector<EntityID> alive;
        std::vector<EntityID> destroy_queue;
        // A manager for each component type
        std::unique_ptr<ComponentManager<StatsComponent>>    statsManager;
        std::unique_ptr<ComponentManager<MovementComponent>> movementManager;
        std::unique_ptr<ComponentManager<PlayerComponent>>   playerManager;
        std::unique_ptr<ComponentManager<MonsterComponent>>  monsterManager;
        //    std::unique_ptr<ComponentManager<EquipmentComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<ItemComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<CraftingComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<MonsterComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<MonsterComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<MonsterComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<MonsterComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
        //    std::unique_ptr<ComponentManager<MonsterComponent>>    monsterManager; // DUPLICATED LINES FOR PRODUCTION CHANGES
    };

    // --- Constructor & Destructor ---

    RiftState::RiftState() : m_pimpl(std::make_unique<Impl>()) {
        m_pimpl->entityManager = std::make_unique<EntityManager>();
        m_pimpl->statsManager = std::make_unique<ComponentManager<StatsComponent>>();
        m_pimpl->movementManager = std::make_unique<ComponentManager<MovementComponent>>();
        m_pimpl->playerManager = std::make_unique<ComponentManager<PlayerComponent>>();
        m_pimpl->monsterManager = std::make_unique<ComponentManager<MonsterComponent>>();

        // Hook into the entity manager's despawn event for robust component cleanup
        m_pimpl->entityManager->onDespawn = [this](EntityID id) {
            m_pimpl->statsManager->remove(id);
            m_pimpl->movementManager->remove(id);
            m_pimpl->playerManager->remove(id);
            m_pimpl->monsterManager->remove(id);
            // ... remove from all other managers
            };
    }

    RiftState::~RiftState() = default;

    // --- API Implementation ---

    EntityID RiftState::create_player(const PlayerCreateParams& params) {
        EntityID id = m_pimpl->entityManager->create(
            /*archetype_id*/ 0, // Players can use an archetype table later if desired
            params.initial_transform,
            params.owner_id,
            EntFlag_Player
        );

        // Basic starter stats & movement (tune as needed)
        m_pimpl->statsManager->add(id, StatsComponent{ 150, 150 });
        m_pimpl->movementManager->add(id, MovementComponent{ 5.0f });

        PlayerComponent pc{};
#if defined(_MSC_VER)
        strncpy_s(pc.name, params.name.c_str(), 31);
#else
        std::strncpy(pc.name, params.name.c_str(), 31);
#endif
        pc.name[31] = '\0';
        m_pimpl->playerManager->add(id, pc);

        return id;
    }

    EntityID RiftState::create_monster(const MonsterCreateParams& params) {
        // Monsters are server-owned; pass 0 or a reserved server ClientID.
        EntityID id = m_pimpl->entityManager->create(
            params.archetype_id,
            params.initial_transform,
            /*owner_id*/ 0,
            EntFlag_Monster
        );

        // Minimal defaults; in production, derive from the archetype/level table.
        // Example tuning: HP scales a bit with level, no "will" by default.
        const int32_t base_hp = 60;
        const int32_t base_will = 0;
        const int32_t hp = base_hp + (params.level * 10);

        m_pimpl->statsManager->add(id, StatsComponent{ hp, base_will });
        m_pimpl->movementManager->add(id, MovementComponent{ 3.25f });

        MonsterComponent mc{};
        mc.archetype_id = params.archetype_id;
        mc.level = params.level;
        m_pimpl->monsterManager->add(id, mc);

        return id;
    }

    void RiftState::destroy_entity(EntityID id) {
        m_pimpl->entityManager->queueDestroy(id);
    }

    void RiftState::flush_destruction_queue() {
        m_pimpl->entityManager->flushDestroy();
    }



    bool RiftState::get_transform(EntityID id, Transform& out_transform) const {
        if (auto* entity = m_pimpl->entityManager->get(id)) {
            out_transform = entity->xform;
            return true;
        }
        return false;
    }

    bool RiftState::get_stats(EntityID id, StatsComponent& out_stats) const {
        if (auto* s = m_pimpl->statsManager->get(id)) {
            out_stats = *s;
            return true;
        }
        return false;
    }

    bool RiftState::set_transform(EntityID id, const Transform& transform) {
        if (auto* entity = m_pimpl->entityManager->get(id)) {
            entity->xform = transform;
            return true;
        }
        return false;
    }

    bool RiftState::apply_damage(EntityID target, EntityID /*instigator*/, int32_t damage) {
        if (damage <= 0) return false; // no-op / invalid

        auto* stats = m_pimpl->statsManager->get(target);
        if (!stats) return false;

        // Clamp and apply
        const int64_t cur_hp = static_cast<int64_t>(stats->health);
        const int64_t new_hp = cur_hp - static_cast<int64_t>(damage);
        stats->health = static_cast<int32_t>(new_hp < 0 ? 0 : new_hp);

        // Handle death/despawn
        if (stats->health <= 0) {
            // Optional: mark dead state on the entity before queuing destroy.
            // If you track alive in the Entity itself, set it false here.
            m_pimpl->entityManager->queueDestroy(target);
        }
        return true;
    }
    bool RiftState::is_alive(EntityID id) const {
        if (!id.valid()) return false;
        // Treat presence of a required component (Transform) as liveness.
        return m_pimpl->transforms.get(id) != nullptr;
    }

    void RiftState::enumerate_entities(const std::function<void(EntityID)>& fn) {
        m_pimpl->entityManager->forEach([&fn](const Entity& e) {
            fn(e.id);
            });
	}

} // namespace RF
