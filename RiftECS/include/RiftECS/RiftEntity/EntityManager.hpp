// File: RiftECS/include/RiftECS/RiftEntity/EntityManager.hpp
#pragma once
#include <vector>
#include <unordered_map>
#include <functional>
#include <cassert>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/EntityMeta.hpp"
#include "include/RiftShared/NetIds.hpp"

namespace RF::ECS {

    class EntityManager {
    public:
        using SpawnCb = std::function<void(const RF::EntityMeta&)>;
        using DespawnCb = std::function<void(RF::EntityID)>;

        EntityManager();

        // lifecycle
        RF::EntityID create(RF::ArchetypeID arche, RF::ClientID owner, uint32_t flags, uint16_t team = 0);
        void         queueDestroy(RF::EntityID id);
        void         flushDestroy();

        // ownership cleanup
        void cleanupOwner(RF::ClientID owner);

        // access
        RF::EntityMeta* get(RF::EntityID id);
        const RF::EntityMeta* get(RF::EntityID id) const;

        template <class Fn>
        void forEach(Fn&& fn) {
            for (auto& e : entities_) if (e.id.valid()) fn(e);
        }

        SpawnCb   onSpawn;
        DespawnCb onDespawn;

    private:
        struct Slot {
            uint8_t  gen{ 1 };
            bool     alive{ false };
            uint32_t nextFree{ 0 };
            uint32_t entityIndex{ 0 }; // dense index
        };

        std::vector<Slot>        slots_;       // slot 0 reserved
        uint32_t                 freeHead_{ 0 };

        std::vector<RF::EntityMeta> entities_;     // dense metas
        std::vector<uint32_t>       denseToSlot_;  // dense idx -> slot idx

        std::vector<RF::EntityID> destroyQ_;
        std::unordered_map<RF::ClientID, std::vector<RF::EntityID>> owned_;

        RF::NetIdGen netIds_;

        uint32_t allocSlot_();
        void     freeSlot_(uint32_t slotIdx);
        void     destroyNow_(RF::EntityID id);
    };

} // namespace RF::ECS
