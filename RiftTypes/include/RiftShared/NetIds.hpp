// File: RiftTypes/include/RiftShared/NetIds.hpp

#pragma once
#include <atomic>
#include <cstdint>

namespace RF {

    using NetEntityID = uint32_t;
    static constexpr NetEntityID kProjectileBit = 0x8000'0000u;
    static constexpr NetEntityID kCounterMask = 0x7FFF'FFFFu;

    struct NetIdGen {
        std::atomic<uint32_t> nextCounter{ 1 }; // 0 reserved

        NetEntityID makeActor() noexcept {
            uint32_t c = nextCounter.fetch_add(1, std::memory_order_relaxed) & kCounterMask;
            if (!c) c = nextCounter.fetch_add(1, std::memory_order_relaxed) & kCounterMask;
            return c;
        }

        NetEntityID makeProjectile() noexcept {
            uint32_t c = nextCounter.fetch_add(1, std::memory_order_relaxed) & kCounterMask;
            if (!c) c = nextCounter.fetch_add(1, std::memory_order_relaxed) & kCounterMask;
            return c | kProjectileBit;
        }
    };

    inline constexpr bool IsProjectile(NetEntityID nid) noexcept { return (nid & kProjectileBit) != 0; }
    inline constexpr bool IsActorLike(NetEntityID nid) noexcept { return (nid & kProjectileBit) == 0; }

} // namespace RF
