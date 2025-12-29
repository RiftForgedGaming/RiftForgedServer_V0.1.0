//#pragma once
//
//#include <unordered_map>
//#include <cstdint>
//#include "../../../include/RiftPhys/IRiftPhysics.hpp"
//
//// Forward decls to avoid dragging Bullet headers into users of this header
//class btDiscreteDynamicsWorld; class btCollisionObject; class btRigidBody;
//class btBroadphaseInterface; class btCollisionDispatcher; class btDefaultCollisionConfiguration;
//class btSequentialImpulseConstraintSolver; class btCollisionShape; struct btDefaultMotionState;
//
//namespace RiftPhys {
//
//    class BulletAdapter final : public IRiftPhysics {
//    public:
//        explicit BulletAdapter(bool topDown = true) : topDown_(topDown) {}
//        ~BulletAdapter() override { shutdown(); }
//
//        // IRiftPhysics
//        void init() override;
//        void shutdown() override;
//        uint32_t create_static(const ShapeDesc& s, const Pose& p) override;
//        uint32_t create_body(const RigidBodyDesc& rb, const Pose& p) override;
//        void destroy(uint32_t eid) override;
//        void step(float dt) override;
//        void set_velocity(uint32_t eid, float vx, float vy, float vz) override;
//        void set_pose_kinematic(uint32_t eid, const Pose& p) override;
//        bool raycast(const float* o, const float* d, float maxT, RayHit& out) override;
//        void fetch_contacts(std::vector<ContactPair>& out) override;
//
//        // Readback pose for state sync (no Bullet types leak)
//        bool get_pose(uint32_t eid, Pose& out) const override;
//
//        bool sweep_capsule(float radius, float height,
//            const Pose& fromPose, const Pose& toPose,
//            uint32_t ignoreEid, SweepHit& out) override;
//
//    private:
//        struct Node {
//            btCollisionObject* obj{ nullptr };
//            btCollisionShape* shape{ nullptr };
//            bool dynamic{ false };
//            bool kinematic{ false };
//            const void* external_data{ nullptr }; // if provided by caller
//            std::vector<uint8_t> owned_data;      // if we loaded/own it
//        };
//
//        btCollisionShape* makeShape(const ShapeDesc&);
//
//    private:
//        btDiscreteDynamicsWorld* world_{ nullptr };
//        btBroadphaseInterface* broad_{ nullptr };
//        btCollisionDispatcher* disp_{ nullptr };
//        btDefaultCollisionConfiguration* cfg_{ nullptr };
//        btSequentialImpulseConstraintSolver* solver_{ nullptr };
//
//        std::unordered_map<uint32_t, Node> nodes_;
//        uint32_t nextId_{ 1 };
//        bool topDown_{ true }; // gravity=0 and lock Y plane
//    };
//
//} // namespace RiftPhys