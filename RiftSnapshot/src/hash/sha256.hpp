#pragma once
#include <cstdint>
#include <cstddef>
#include <array>
#include <cstring>
#include <sodium.h>

namespace rfsnap {

    using Hash32 = std::array<std::uint8_t, crypto_hash_sha256_BYTES>;

    inline Hash32 Sha256(const void* data, std::size_t len) {
        Hash32 out{};
        crypto_hash_sha256(reinterpret_cast<unsigned char*>(out.data()),
            reinterpret_cast<const unsigned char*>(data),
            static_cast<unsigned long long>(len));
        return out;
    }

    inline Hash32 Sha256_3(const void* a, std::size_t al,
        const void* b, std::size_t bl,
        const void* c, std::size_t cl) {
        crypto_hash_sha256_state st;
        crypto_hash_sha256_init(&st);
        crypto_hash_sha256_update(&st, reinterpret_cast<const unsigned char*>(a), (unsigned long long)al);
        crypto_hash_sha256_update(&st, reinterpret_cast<const unsigned char*>(b), (unsigned long long)bl);
        crypto_hash_sha256_update(&st, reinterpret_cast<const unsigned char*>(c), (unsigned long long)cl);
        Hash32 out{};
        crypto_hash_sha256_final(&st, reinterpret_cast<unsigned char*>(out.data()));
        return out;
    }

    inline void WriteLE64(std::uint8_t out[8], std::uint64_t v) {
        out[0] = (std::uint8_t)(v);
        out[1] = (std::uint8_t)(v >> 8);
        out[2] = (std::uint8_t)(v >> 16);
        out[3] = (std::uint8_t)(v >> 24);
        out[4] = (std::uint8_t)(v >> 32);
        out[5] = (std::uint8_t)(v >> 40);
        out[6] = (std::uint8_t)(v >> 48);
        out[7] = (std::uint8_t)(v >> 56);
    }

    inline void WriteLE16(std::uint8_t out[2], std::uint16_t v) {
        out[0] = (std::uint8_t)(v);
        out[1] = (std::uint8_t)(v >> 8);
    }

} // namespace rfsnap
