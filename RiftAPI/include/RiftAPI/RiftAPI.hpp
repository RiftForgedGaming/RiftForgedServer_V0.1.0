// RiftAPI.hpp - high-level API for game/AI code to interact with the world via an Adapter
#pragma once
#include <utility>
#include "Types.hpp"
#include "Adapter.hpp"

namespace RiftAPI {

    class API {
    public:
        API() = default;
        explicit API(Adapter a) : adapter(std::move(a)) {}

        Adapter& get() { return adapter; }
        const Adapter& get() const { return adapter; }

        // Read
        const RF::Transform& getTransform(RF::EntityID id) const { return adapter.getTransform(id); }
        uint16_t             getTeam(RF::EntityID id)      const { return adapter.getTeam(id); }
        bool                 isAlive(RF::EntityID id)      const { return adapter.isAlive(id); }
        void querySphere(const Vec3& c, float r, uint16_t mask, std::vector<Nearby>& out) const {
            adapter.querySphere(c, r, mask, out);
        }

        // Write
        RF::EntityID spawn(const SpawnParams& p) { return adapter.spawn(p); }
        bool         despawn(RF::EntityID id) { return adapter.despawn(id); }
        void         teleport(RF::EntityID id, const Vec3& p, float yaw) { adapter.teleport(id, p, yaw); }
        void         setDesiredVelocity(RF::EntityID id, const Vec3& v) { adapter.setDesiredVelocity(id, v); }
        void         faceYaw(RF::EntityID id, float yaw) { adapter.faceYaw(id, yaw); }
        void         applyDamage(RF::EntityID t, RF::EntityID s, int a) { adapter.applyDamage(t, s, a); }
        void meleeSwing(RF::EntityID e, float r, int dmg) { if (adapter.meleeSwing) adapter.meleeSwing(e, r, dmg); }
        void fireBow(RF::EntityID e, const Vec3& t, float r, int dmg) { if (adapter.fireBow) adapter.fireBow(e, t, r, dmg); }
        // Tags
        void tagAdd(const char* tag, RF::EntityID id) { if (tag) adapter.tagAdd(tag, id); }
        void tagRemove(const char* tag, RF::EntityID id) { if (tag) adapter.tagRemove(tag, id); }
        void tagCollect(const char* tag, std::vector<RF::EntityID>& o) const { if (tag) adapter.tagCollect(tag, o); }

        // Phys/Nav
        bool los(const Vec3& a, const Vec3& b) const { return adapter.losRay(a, b); }
        bool path(const Vec3& a, const Vec3& b, std::vector<Vec3>& o) { return adapter.findPath(a, b, o); }
        Vec3 project(const Vec3& p) const { return adapter.projectToNav ? adapter.projectToNav(p) : p; }

    private:
        Adapter adapter{};
    };

} // namespace RiftAPI
