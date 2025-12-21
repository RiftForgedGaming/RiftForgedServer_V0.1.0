// File: RiftTypes/include/RiftShared/Statuses.hpp
#pragma once
#include <cstdint>
#include <cstddef>

namespace RF {

    // Tune later. Keep small for snapshot size + cache friendliness.
    inline constexpr std::size_t kMaxStatusesPerEntity = 4;

    struct StatusInstance {
        uint32_t id{ 0 };          // StableId("Searing") or numeric id
        float    remaining_s{ 0.f };
        float    data{ 0.f };      // optional scalar payload
    };

    // ---------------------------------------------------------------------
    // Generic helpers: work with ANY container that has:
    //   - StatusInstance slots[kMaxStatusesPerEntity]
    //   - uint8_t count
    // ---------------------------------------------------------------------

    template <class StatusContainer>
    inline bool has_status(const StatusContainer& sc, uint32_t id) {
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) return true;
        }
        return false;
    }

    template <class StatusContainer>
    inline void remove_status(StatusContainer& sc, uint32_t id) {
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) {
                const std::uint8_t last = static_cast<std::uint8_t>(sc.count - 1);
                sc.slots[i] = sc.slots[last];
                sc.count = last;
                return;
            }
        }
    }

    template <class StatusContainer>
    inline void upsert_status(StatusContainer& sc,
        uint32_t id,
        float duration_s,
        float data,
        bool refresh)
    {
        // Extend existing
        for (std::uint8_t i = 0; i < sc.count; ++i) {
            if (sc.slots[i].id == id) {
                if (refresh) {
                    sc.slots[i].remaining_s = duration_s;
                    sc.slots[i].data = data;
                }
                return;
            }
        }

        // New slot
        if (sc.count >= kMaxStatusesPerEntity) {
            // Drop if full for now (later: priority/stacking rules)
            return;
        }

        StatusInstance inst{};
        inst.id = id;
        inst.remaining_s = duration_s;
        inst.data = data;

        sc.slots[sc.count++] = inst;
    }

} // namespace RF
