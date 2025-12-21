// RiftTypes/include/RiftShared/StableId.hpp

#pragma once
#include <cstdint>
#include <string_view>

namespace RF {

    constexpr std::uint32_t Fnv1a32(std::string_view s) noexcept {
        std::uint32_t h = 2166136261u;
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        return h;
    }

    constexpr std::uint64_t Fnv1a64(std::string_view s) noexcept {
        std::uint64_t h = 14695981039346656037ull;
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
        return h;
    }

    constexpr std::uint32_t Fnv1a32Append(std::uint32_t h, std::string_view s) noexcept {
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        return h;
    }

    constexpr std::uint64_t Fnv1a64Append(std::uint64_t h, std::string_view s) noexcept {
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
        return h;
    }

    constexpr std::uint32_t Fnv1a32Join(std::string_view a, std::string_view b) noexcept {
        std::uint32_t h = 2166136261u;
        h = Fnv1a32Append(h, a);
        h = Fnv1a32Append(h, b);
        return h;
    }

    constexpr std::uint64_t Fnv1a64Join(std::string_view a, std::string_view b) noexcept {
        std::uint64_t h = 14695981039346656037ull;
        h = Fnv1a64Append(h, a);
        h = Fnv1a64Append(h, b);
        return h;
    }

} // namespace RF
