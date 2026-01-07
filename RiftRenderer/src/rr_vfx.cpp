// rr_vfx.cpp
#include "include/RiftRenderer/rr_vfx.hpp"

namespace rr::vfx {

    void ParticleSystem::SpawnBurst(float x, float y, float z, int count, uint32_t color, float speed) {
        for (int i = 0; i < count; ++i) {
            Particle p;
            p.x = x; p.y = y; p.z = z;
            float th = (float)(rand() % 628) / 100.0f;
            float ph = (float)(rand() % 314) / 100.0f;
            p.vx = sin(th) * cos(ph) * speed;
            p.vy = abs(cos(ph)) * speed;
            p.vz = cos(th) * cos(ph) * speed;
            p.life = 1.0f; p.maxLife = 1.0f;
            p.color = color;
            p.size = 0.15f;
            active_.push_back(p);
        }
    }

    void ParticleSystem::SpawnTrail(float x1, float y1, float z1, float x2, float y2, float z2, uint32_t color) {
        int steps = 50;
        for (int i = 0; i < steps; ++i) {
            float t = (float)i / (steps - 1);
            Particle p;
            p.x = x1 + (x2 - x1) * t;
            p.y = y1 + (y2 - y1) * t + 0.8f;
            p.z = z1 + (z2 - z1) * t;
            p.vx = 0; p.vy = 0.2f; p.vz = 0;
            p.life = 0.6f + t * 0.2f;
            p.maxLife = p.life;
            p.color = color;
            p.size = 0.25f;
            active_.push_back(p);
        }
    }
    void ParticleSystem::SpawnLaser(float x1, float y1, float z1,
        float x2, float y2, float z2,
        uint32_t color, float thickness, float duration)
    {
        int segments = 6; // how many quads along the beam
        for (int i = 0; i <= segments; ++i) {
            float t = (float)i / segments;
            Particle p;
            p.x = x1 + (x2 - x1) * t;
            p.y = y1 + (y2 - y1) * t;
            p.z = z1 + (z2 - z1) * t;
            p.vx = 0; p.vy = 0; p.vz = 0; // Laser is instant / fixed
            p.life = duration;
            p.maxLife = duration;
            p.color = color;
            p.size = thickness; // beam thickness
            active_.push_back(p);
        }

        // Optional: impact burst at end
        SpawnBurst(x2, y2, z2, 8, color, 0.5f);
    }

    void ParticleSystem::Update(float dt) {
        for (auto it = active_.begin(); it != active_.end();) {
            it->life -= dt;
            it->x += it->vx * dt;
            it->y += it->vy * dt;
            it->z += it->vz * dt;
            it->vy -= 9.8f * dt; // Gravity

            if (it->life <= 0) it = active_.erase(it);
            else ++it;
        }
    }

    void ParticleSystem::BuildGeometry(const float* view, std::vector<ParticleVertex>& outVerts) {
        if (active_.empty()) return;

        // Camera vectors (Column-Major view matrix)
        // Right = Col 0, Up = Col 1
        float camRight[3] = { view[0], view[4], view[8] };
        float camUp[3] = { view[1], view[5], view[9] };

        outVerts.reserve(outVerts.size() + active_.size() * 6);

        for (const auto& p : active_) {
            float s = p.size * (p.life / p.maxLife);
            uint32_t c = p.color;

            auto addVert = [&](float u, float v) {
                float px = p.x + (u - 0.5f) * s * camRight[0] + (v - 0.5f) * s * camUp[0];
                float py = p.y + (u - 0.5f) * s * camRight[1] + (v - 0.5f) * s * camUp[1];
                float pz = p.z + (u - 0.5f) * s * camRight[2] + (v - 0.5f) * s * camUp[2];
                outVerts.push_back({ px, py, pz, c, u, v });
                };

            // Quad: 0,0 -> 1,0 -> 0,1 ...
            addVert(0, 0); addVert(1, 0); addVert(0, 1);
            addVert(1, 0); addVert(1, 1); addVert(0, 1);
        }
    }
}