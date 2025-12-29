// File: RiftECS/src/RiftECS/Registry.cpp
#include "include/RiftECS/RiftRegistry/Registry.hpp"

namespace RF::ECS {

    Registry::Registry() {
        // Guarantee: if an entity despawns, all its components are purged.
        entities_.onDespawn = [this](RF::EntityID id) {
            this->purge_all(id);
            };
    }

    Registry::~Registry() = default;

    RF::EntityID Registry::create(RF::ArchetypeID arche,
        RF::ClientID owner,
        uint32_t flags,
        uint16_t team)
    {
        return entities_.create(arche, owner, flags, team);
    }

    void Registry::destroy(RF::EntityID id) {
        if (!id.valid()) return;
        entities_.queueDestroy(id);
    }

    void Registry::flush_destroy() {
        entities_.flushDestroy(); // purge happens via onDespawn
    }

    void Registry::cleanup_owner(RF::ClientID owner) {
        entities_.cleanupOwner(owner);
    }

    bool Registry::alive(RF::EntityID id) const {
        return entities_.get(id) != nullptr;
    }

    void Registry::purge_all(RF::EntityID id) {
        // Spatial
        transforms_.remove(id);
        parents_.remove(id);
        localTransforms_.remove(id);
        anchors_.remove(id);

        // Physics
        physHandles_.remove(id);
        physBodies_.remove(id);
        colliders_.remove(id);

        // Gameplay / stats
        stats_.remove(id);
        status_.remove(id);
        modifiers_.remove(id);
        movement_.remove(id);
        animation_.remove(id);

        // Progression / identity
        progression_.remove(id);
        players_.remove(id);
        ascension_.remove(id);
        inventories_.remove(id);
        abilityLoadouts_.remove(id);
        // Projectiles
        projBallistic_.remove(id);
        projHitscan_.remove(id);
        combatants_.remove(id);
        // Wallets
        shimmerWallet_.remove(id);
        particleWallet_.remove(id);
        eventWallet_.remove(id);

        // AI / bosses
        monsters_.remove(id);
        bosses_.remove(id);
        vaelith_.remove(id);

        // Replication / dirty
        replication_.remove(id);
        dirty_.remove(id);
    }

} // namespace RF::ECS
