#pragma once

#include <cstdint>
#include <cmath>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

namespace RiftAbilities::Player::Riftstep {

    struct ExecuteContext {
        RF::EntityID eid;   // who is stepping
        RF::Vec3     from;  // current world position
        RF::Vec3     dir;   // desired world-space direction (can be zero)
        float        maxRange{ 6.0f };
    };

    struct Result {
        RF::Vec3 from{ 0.f, 0.f, 0.f };
        RF::Vec3 to{ 0.f, 0.f, 0.f };
        RF::Vec3 final{ 0.f, 0.f, 0.f };
        bool     hit{ false };        // physics / world decide this later
        float    fraction{ 1.0f };    // 0..1 along the ray
    };

    inline Result Execute(const ExecuteContext& ctx)
    {
        Result out{};
        out.from = ctx.from;

        RF::Vec3 d = ctx.dir;
        const float len2 = d.x * d.x + d.y * d.y + d.z * d.z;

        if (len2 < 1e-6f) {
            // default +Y if input is garbage / zero
            d.x = 0.f; d.y = 1.f; d.z = 0.f;
        }
        else {
            const float inv = 1.0f / std::sqrt(len2);
            d.x *= inv; d.y *= inv; d.z *= inv;
        }

        out.to.x = ctx.from.x + d.x * ctx.maxRange;
        out.to.y = ctx.from.y + d.y * ctx.maxRange;
        out.to.z = ctx.from.z + d.z * ctx.maxRange;

        // Until physics/world are involved, "final" is just ideal target.
        out.final = out.to;
        out.hit = false;
        out.fraction = 1.0f;

        return out;
    }

} // namespace RiftAbilities::Player::Riftstep
