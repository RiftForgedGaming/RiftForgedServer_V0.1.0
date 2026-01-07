// rr_vfx.hpp

#pragma once
#include <vector>
#include <cstdint>
#include <algorithm>

#include "include/RiftShared/Math.hpp"

namespace rr::vfx {

    struct Particle {
        float x, y, z;
        float vx, vy, vz;
        float life, maxLife;
        uint32_t color; // 0xAABBGGRR
        float size;
    };

    struct ParticleVertex {
        float x, y, z;
        uint32_t color;
        float u, v;
    };

    struct LaserBeam {
        RF::Vec3 start;
        RF::Vec3 end;
        uint32_t color;
        float thickness;
        float duration;
        float life;
    };

    class ParticleSystem {
        std::vector<Particle> active_;
    public:
        void SpawnBurst(float x, float y, float z, int count, uint32_t color, float speed = 2.0f);
        void SpawnTrail(float x1, float y1, float z1, float x2, float y2, float z2, uint32_t color);
        void SpawnLaser(float x1, float y1, float z1,
            float x2, float y2, float z2,
            uint32_t color, float thickness, float duration);
        // Simulation Step
        void Update(float dt);

        // Generation Step: Fills vertex buffer for renderer
        void BuildGeometry(const float* viewCM, std::vector<ParticleVertex>& outVerts);
    };
}