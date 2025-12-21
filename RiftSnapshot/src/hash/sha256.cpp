#pragma once
#include <cstdint>
#include <array>
#include <cstring>
#include "sha256.hpp"

namespace rfsnap {

    struct HashChain {
        Hash32 chain{};      // rolling commitment
        bool   started = false;

        std::uint16_t hz = 25;
        std::array<std::uint8_t, 16> clip_id{};
        std::uint64_t tick0 = 0;

        // chain_0 = H("RiftClipChainV1" || clip_id || tick0_le || hz_le)
        void Begin(std::uint64_t firstTick) {
            tick0 = firstTick;
            const char tag[] = "RiftClipChainV1";
            std::uint8_t tick_le[8]; WriteLE64(tick_le, tick0);
            std::uint8_t hz_le[2];   WriteLE16(hz_le, hz);

            // 4-part hash: tag, clip_id, tick0, hz
            crypto_hash_sha256_state st;
            crypto_hash_sha256_init(&st);
            crypto_hash_sha256_update(&st, (const unsigned char*)tag, (unsigned long long)(sizeof(tag) - 1));
            crypto_hash_sha256_update(&st, (const unsigned char*)clip_id.data(), 16);
            crypto_hash_sha256_update(&st, (const unsigned char*)tick_le, 8);
            crypto_hash_sha256_update(&st, (const unsigned char*)hz_le, 2);
            crypto_hash_sha256_final(&st, chain.data());

            started = true;
        }

        // bytes must be EXACT frame = [Wire::PackHeader output] + [payload]
        Hash32 PushFrame(std::uint64_t tick, const std::uint8_t* bytes, std::uint32_t len) {
            if (!started) Begin(tick);

            const Hash32 frame_hash = Sha256(bytes, len);

            std::uint8_t tick_le[8]; WriteLE64(tick_le, tick);

            // chain_i = H(chain_{i-1} || frame_hash || tick_le)
            Hash32 next = Sha256_3(chain.data(), chain.size(), frame_hash.data(), frame_hash.size(), tick_le, 8);
            chain = next;
            return frame_hash;
        }
    };

} // namespace rfsnap
