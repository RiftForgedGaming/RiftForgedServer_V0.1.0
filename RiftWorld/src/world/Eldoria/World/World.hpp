// World.hpp (excerpt)
#pragma once
#include "../../../../../RiftState/src/Entities/EntityManager/EntityManager.hpp"

namespace RF {
    struct World {
        EntityManager ents;

        // called by net thread via a lock-free queue, consumed on sim thread
        void onClientDisconnected(ClientID c) {
            // enqueue a job to call ents.cleanupOwner(c)
            pendingDisconnects.push_back(c);
        }

        void tick(float dt) {
            // apply pending disconnects at a safe boundary
            for (auto c : pendingDisconnects) ents.cleanupOwner(c);
            pendingDisconnects.clear();

            // ... simulate, AI, physics, snapshots ...

            ents.flushDestroy(); // finalize removals after simulation
        }

        // convenience for player spawn
        EntityID spawnPlayer(ClientID c, const Transform& t) {
            return ents.create(/*arche*/0, t, c, EntFlag_Player);
        }

        // convenience for NPC spawn
        EntityID spawnNPC(ArchetypeID a, const Transform& t) {
            return ents.create(a, t, /*owner*/0, EntFlag_NPC);
        }

        std::vector<ClientID> pendingDisconnects;
    };
}
