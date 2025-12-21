//#pragma once
//#include <cstdint>
//#include <vector>
//
//
//namespace RiftPhys {
//
//	struct Pose { float px, py, pz; float yaw; };
//
//	enum class ShapeKind : uint8_t { Box, Sphere, Capsule, Heightfield, TriMesh };
//
//	struct PhysMaterial { float friction{ 0.6f }; float restitution{ 0.0f }; };
//
//	struct ShapeDesc {
//		ShapeKind kind{ ShapeKind::Sphere };
//		float x{ 0 }, y{ 0 }, z{ 0 }; // box half extents; sphere radius in x; capsule r=x,h=y
//		PhysMaterial mat{};
//		const void* cookedA{ nullptr };
//		const void* cookedB{ nullptr };
//	};
//
//	struct RigidBodyDesc {
//		bool  dynamic{ true };
//		float mass{ 1.0f };
//		bool  ccd{ false };
//		bool  kinematic{ false };
//		ShapeDesc shape{};
//	};
//	
//	struct SweepHit { uint32_t eid; float px, py, pz, nx, ny, nz, t; bool startedOverlapping; };
//	struct RayHit { uint32_t eid{ 0 }; float px{}, py{}, pz{}; float nx{}, ny{}, nz{}; float t{}; };
//	struct ContactPair { uint32_t a{ 0 }, b{ 0 }; };
//
//	class IRiftPhysics {
//	public:
//		virtual ~IRiftPhysics() = default;
//		virtual void init() = 0;
//		virtual void shutdown() = 0;
//		virtual uint32_t create_static(const ShapeDesc&, const Pose&) = 0;
//		virtual uint32_t create_body(const RigidBodyDesc&, const Pose&) = 0;
//		virtual void destroy(uint32_t eid) = 0;
//		virtual void step(float dt) = 0; // fixed step only
//		virtual void set_velocity(uint32_t eid, float vx, float vy, float vz) = 0;
//		virtual void set_pose_kinematic(uint32_t eid, const Pose&) = 0;
//		virtual bool raycast(const float* o, const float* d, float maxT, RayHit&) = 0;
//		virtual void fetch_contacts(std::vector<ContactPair>& out) = 0;
//		virtual bool get_pose(uint32_t eid, Pose& out) const = 0; // NEW
//		virtual bool sweep_capsule(float radius, float height, const Pose& from, const Pose& to, uint32_t ignoreEid, SweepHit& out) = 0;
//	};
//
//	enum class HeightSampleType : uint8_t { U16, F32 };
//
//	struct HeightfieldInfo {
//		int   width{ 0 };              // samples in X
//		int   height{ 0 };             // samples in Y
//		HeightSampleType type{ HeightSampleType::F32 };
//
//		const void* data{ nullptr }; // pointer to raw height array (must outlive the shape)
//
//		// World scaling
//		float metersPerSampleX{ 1.0f };
//		float metersPerSampleY{ 1.0f };
//
//		// Height range in world units (used by Bullet’s internal AABB)
//		float minHeight{ 0.0f };
//		float maxHeight{ 100.0f };
//
//		// 0=X, 1=Y, 2=Z (we’re Z-up)
//		int   upAxis{ 2 };
//
//		// Only used when type==U16. Converts raw sample → meters: worldH = raw * heightScale.
//		float heightScale{ 1.0f };
//
//		bool  flipQuadEdges{ false };
//	};
//
//
//} // namespace RiftPhys