//#include "include/RiftPhysBullet/api/rp_world.hpp"
//#include "include/RiftPhysBullet/api/rp_shape.hpp"
//#include "include/RiftPhysBullet/api/rp_body.hpp"
//#include "include/RiftPhysBullet/api/rp_queries.hpp"
//
//#include <iostream>
//#include <iomanip>
//#include <cmath>
//
//static void PrintVec3(const char* label, const rp::Vec3& v) {
//    std::cout << label << "(" << v.x << ", " << v.y << ", " << v.z << ")";
//}
//
//int main() {
//    std::cout << std::fixed << std::setprecision(6);
//    std::cout << "=== riftphys-bullet-test: StaticPlane + Gravity ===\n";
//
//    // World
//    rp::WorldDesc wd{};
//    wd.gravity = { 0.0f, 0.0f, 0.0f }; // start OFF
//    wd.solverIterations = 10;
//    wd.enableCcd = true;
//
//    std::cout << "[1] Creating World...\n";
//    PrintVec3("    gravity=", wd.gravity); std::cout << "\n";
//    rp::World* W = rp::World::Create(wd);
//    if (!W) { std::cout << "    ERROR: World::Create failed\n"; return 1; }
//    std::cout << "    OK: World @ " << (void*)W << "\n";
//
//    // Shapes
//    std::cout << "[2] Creating shapes...\n";
//    rp::StaticPlaneShapeDesc pdesc{};
//    pdesc.normal = { 0.0f, 1.0f, 0.0f };
//    pdesc.constant = 0.0f; // plane at y=0
//
//    rp::ShapeId planeShape = rp::CreateStaticPlaneShape(*W, pdesc);
//    std::cout << "    plane ShapeId=" << planeShape << " (infinite)\n";
//
//    const float radius = 0.5f;
//    rp::ShapeId sphereShape = rp::CreateSphereShape(*W, { radius });
//    std::cout << "    sphere ShapeId=" << sphereShape << " radius=" << radius << "\n";
//
//    if (planeShape == rp::kInvalidShape || sphereShape == rp::kInvalidShape) {
//        std::cout << "    ERROR: shape creation failed\n";
//        rp::World::Destroy(W);
//        return 1;
//    }
//
//    // Bodies
//    std::cout << "[3] Creating bodies...\n";
//    rp::BodyDesc ground{};
//    ground.shape = planeShape;
//    ground.bodyType = rp::BodyType::Static;
//    ground.pose.pos = { 0,0,0 };
//    ground.pose.rot = { 0,0,0,1 };
//    rp::BodyId groundId = rp::CreateBody(*W, ground);
//    std::cout << "    ground BodyId=" << groundId << "\n";
//
//    rp::BodyDesc ball{};
//    ball.shape = sphereShape;
//    ball.bodyType = rp::BodyType::Dynamic;
//    ball.mass = 1.0f;
//    ball.pose.pos = { 0.0f, 5.0f, 0.0f };
//    ball.pose.rot = { 0,0,0,1 };
//    ball.linearDamping = 0.0f;
//    ball.angularDamping = 0.0f;
//    ball.startAwake = true;
//    rp::BodyId ballId = rp::CreateBody(*W, ball);
//    std::cout << "    ball   BodyId=" << ballId << "\n";
//
//    if (groundId == rp::kInvalidBody || ballId == rp::kInvalidBody) {
//        std::cout << "    ERROR: body creation failed\n";
//        rp::World::Destroy(W);
//        return 1;
//    }
//
//    auto p0 = rp::GetBodyPose(*W, ballId);
//    PrintVec3("    initial ball.pos=", p0.pos); std::cout << "\n";
//    std::cout << "    expected rest height near y=" << (0.0f + radius) << " (plane_y + radius)\n";
//
//    // Phase A: gravity OFF should not move
//    std::cout << "[4] Step 60 frames with gravity OFF (should NOT move)...\n";
//    for (int i = 0; i < 60; ++i) {
//        W->Step(1.0f / 60.0f, 1, 1.0f / 60.0f);
//    }
//    auto p_off = rp::GetBodyPose(*W, ballId);
//    std::cout << "    after OFF: ";
//    PrintVec3("ball.pos=", p_off.pos);
//    std::cout << "  deltaY=" << (p_off.pos.y - p0.pos.y) << "\n";
//
//    // Phase B: gravity ON (requires an API; if you don't have it yet, add World::SetGravity)
//    // If you already added SetGravity, use it. Otherwise, temporarily re-create the world with gravity on.
//    std::cout << "[5] Turning gravity ON...\n";
//    // Option 1 (preferred): expose rp::SetWorldGravity(World&, Vec3) in your API.
//    rp::SetWorldGravity(*W, {0.0f, -9.81f, 0.0f});
//
//    // TEMP WORKAROUND if you DON'T have SetWorldGravity yet:
//    // Destroy and rebuild world with gravity ON (keeps the test runnable while API catches up).
//    std::cout << "    NOTE: If you don't have a gravity setter yet, rebuild the world here.\n";
//    std::cout << "          (Preferred next step: add rp::SetWorldGravity)\n";
//
//    // --- If you DO have the setter, uncomment this block and delete the note above ---
//    // rp::SetWorldGravity(*W, {0.0f, -9.81f, 0.0f});
//    // std::cout << "    gravity=(0,-9.81,0)\n";
//
//    std::cout << "[6] Stepping 240 frames (4 seconds) expecting fall + contact...\n";
//    for (int i = 0; i < 240; ++i) {
//        W->Step(1.0f / 60.0f, 1, 1.0f / 60.0f);
//
//        if ((i % 60) == 0) {
//            auto p = rp::GetBodyPose(*W, ballId);
//            auto v = rp::GetBodyVelocity(*W, ballId);
//
//            std::cout << "    t=" << (i / 60) << "s ";
//            PrintVec3("pos=", p.pos);
//            std::cout << " ";
//            PrintVec3("vel.lin=", v.lin);
//            std::cout << "\n";
//
//            // Raycast each second: no ignore hits sphere, ignore hits plane
//            rp::RaycastHit h1 = rp::Raycast(*W, { {0,10,0}, {0,-10,0}, rp::kInvalidBody });
//            rp::RaycastHit h2 = rp::Raycast(*W, { {0,10,0}, {0,-10,0}, ballId });
//
//            std::cout << "        ray(no ignore): hit=" << (h1.hit ? "true" : "false")
//                << " y=" << h1.point.y << " body=" << h1.body << "\n";
//            std::cout << "        ray(ignore ball): hit=" << (h2.hit ? "true" : "false")
//                << " y=" << h2.point.y << " body=" << h2.body << " (expect y~0 body==groundId)\n";
//        }
//    }
//
//    auto pf = rp::GetBodyPose(*W, ballId);
//    std::cout << "[7] Final ball pose: ";
//    PrintVec3("pos=", pf.pos);
//    std::cout << "\n";
//    std::cout << "    If gravity ON + plane contact works, final y should be close to " << (0.0f + radius) << "\n";
//
//    std::cout << "[8] Destroying world...\n";
//    rp::World::Destroy(W);
//    std::cout << "=== Done ===\n";
//    return 0;
//}
