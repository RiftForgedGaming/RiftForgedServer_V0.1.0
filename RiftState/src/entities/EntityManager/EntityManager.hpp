// EntityManager.hpp
#pragma once 
#include "../Entity/Entity.hpp"
#include <vector>
#include <unordered_map>
#include <functional>
#include <cassert>

namespace RF {

    class EntityManager {
    public:
        using SpawnCb = std::function<void(const Entity&)>;
        using DespawnCb = std::function<void(EntityID)>;

        EntityManager();

        // lifecycle
        EntityID create(ArchetypeID arche, const Transform& t, ClientID owner, uint32_t flags);
        void     queueDestroy(EntityID id);     // safe during iteration
        void     flushDestroy();                // call at end of sim tick

        // ownership cleanup
        void     cleanupOwner(ClientID owner);  // call on disconnect

        // access
        Entity* get(EntityID id);
        const Entity* get(EntityID id) const;

        // broadcast hooks (wire these to your net/event bus)
        SpawnCb   onSpawn;
        DespawnCb onDespawn;

        // iterate
        template <class Fn>
        void forEach(Fn&& fn) {
            for (auto& e : m_entities) if (e.id.valid()) fn(e);
        }

    private:
        struct Slot {
            uint8_t  gen{ 1 };   // start at 1 so index>0 + gen>0 gives nonzero EID
            bool     alive{ false };
            uint32_t nextFree{ 0 }; // freelist
            uint32_t entityIndex{ 0 }; // index into m_entities, or UINT32_MAX when free
        };

        std::vector<Slot>    m_slots;       // slot 0 is reserved
        uint32_t             m_freeHead{ 0 }; // 0 = empty
        std::vector<Entity>  m_entities;    // dense array
        std::vector<uint32_t> m_denseToSlot; // map dense index -> slot index

        std::vector<EntityID> m_destroyQ;
        std::unordered_map<ClientID, std::vector<EntityID>> m_owned;

        uint32_t allocSlot();
        void     freeSlot(uint32_t slotIdx);
        void     destroyNow(EntityID id);
    };

} // namespace RF
