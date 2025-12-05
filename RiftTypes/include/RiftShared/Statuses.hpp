#pragma once
#include <cstdint>
#include <array>

namespace RF {

    // You don’t need many at once; tune this later if needed.
    constexpr std::size_t kMaxStatusesPerEntity = 4;

    struct StatusInstance {
        uint32_t id{ 0 };          // 4097 = Searing, 4104 = Stunned, etc.
        float    remaining_s{ 0 }; // time to live
        float    data{ 0.0f };     // per-instance scalar (if you ever need it)
    };

    struct StatusComponent {
        StatusInstance slots[kMaxStatusesPerEntity];
        std::uint8_t   count{ 0 };
    };

    inline bool has_status(const StatusComponent& sc, uint32_t id) {
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) return true;
        }
        return false;
    }

    inline void remove_status(StatusComponent& sc, uint32_t id) {
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) {
                const std::uint8_t last = sc.count - 1;
                sc.slots[i] = sc.slots[last];
                sc.count = last;
                return;
            }
        }
    }

    inline void upsert_status(StatusComponent& sc,
        uint32_t id,
        float duration_s,
        float data,
        bool refresh)
    {
        // Try to extend existing
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) {
                if (refresh) {
                    // Simple “refresh” semantics; refine later for diminish/none
                    sc.slots[i].remaining_s = duration_s;
                    sc.slots[i].data = data;
                }
                return;
            }
        }

        // New slot
        if (sc.count >= kMaxStatusesPerEntity) {
            // For now, drop if full; you can add priority rules later
            return;
        }

        StatusInstance inst{};
        inst.id = id;
        inst.remaining_s = duration_s;
        inst.data = data;

        sc.slots[sc.count++] = inst;
    }

} // namespace RF
