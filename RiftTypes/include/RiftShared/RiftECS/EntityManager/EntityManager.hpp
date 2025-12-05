#pragma once
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Entity.hpp"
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
        void     queueDestroy(EntityID id);
        void     flushDestroy();

        // ownership cleanup
        void     cleanupOwner(ClientID owner);

        // access
        Entity* get(EntityID id);
        const Entity* get(EntityID id) const;

        // broadcast hooks
        SpawnCb   onSpawn;
        DespawnCb onDespawn;

        template <class Fn>
        void forEach(Fn&& fn) {
            for (auto& e : m_entities) if (e.id.valid()) fn(e);
        }

    private:
        struct Slot {
            uint8_t  gen{ 1 };
            bool     alive{ false };
            uint32_t nextFree{ 0 };
            uint32_t entityIndex{ 0 };
        };

        std::vector<Slot>     m_slots;        // slot 0 reserved
        uint32_t              m_freeHead{ 0 }; // freelist head (0 = none)
        std::vector<Entity>   m_entities;     // dense storage
        std::vector<uint32_t> m_denseToSlot;  // denseIdx -> slotIdx

        std::vector<EntityID> m_destroyQ;
        std::unordered_map<ClientID, std::vector<EntityID>> m_owned;

        // NEW: wire ID generator
        NetIdGen m_netIds;

        uint32_t allocSlot();
        void     freeSlot(uint32_t slotIdx);
        void     destroyNow(EntityID id);
    };

} // namespace RF
