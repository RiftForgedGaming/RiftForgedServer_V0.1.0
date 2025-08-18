// =========================== RiftTime.cpp ===========================
#include "pch.h"
#include "../../include/RiftTime/RiftTime.hpp"
#include <cstdio>
#include <cstring>
#include <cassert>

namespace RFT {

    // ---------------- Hash impl ----------------
    void RtHasher::add_bytes(const void* data, size_t len) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        uint64_t h = h_;
        for (size_t i = 0; i < len; ++i) { h ^= p[i]; h *= 1099511628211ull; }
        h_ = h;
    }
    void RtHasher::add_u64(uint64_t v) {
        add_bytes(&v, sizeof(v));
    }
    void RtHasher::add_u32(uint32_t v) {
        add_bytes(&v, sizeof(v));
    }
    void RtHasher::add_f32(float f) {
        add_bytes(&f, sizeof(f));
    }

    // ---------------- Little-endian helpers ----------------
    static inline void w16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v & 0xFF); p[1] = uint8_t((v >> 8) & 0xFF); }
    static inline void w32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v & 0xFF); p[1] = uint8_t((v >> 8) & 0xFF); p[2] = uint8_t((v >> 16) & 0xFF); p[3] = uint8_t((v >> 24) & 0xFF); }
    static inline void w64(uint8_t* p, uint64_t v) { w32(p, uint32_t(v & 0xFFFFFFFFull)); w32(p + 4, uint32_t((v >> 32) & 0xFFFFFFFFull)); }
    static inline uint16_t r16(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
    static inline uint32_t r32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
    static inline uint64_t r64(const uint8_t* p) { return uint64_t(r32(p)) | (uint64_t(r32(p + 4)) << 32); }

    // ---------------- Recorder ----------------
    RtRecorder::RtRecorder() {}
    RtRecorder::~RtRecorder() { end(); }

    bool RtRecorder::begin(const std::string& path, uint32_t dt_us, uint64_t start_tick) {
        end();
#ifdef _MSC_VER
        FILE* f = nullptr; fopen_s(&f, path.c_str(), "wb");
#else
        FILE* f = std::fopen(path.c_str(), "wb");
#endif
        if (!f) return false;
        file_ = f; open_ = true;
        if (!write_header(dt_us, start_tick)) { end(); return false; }
        return true;
    }

    bool RtRecorder::write_header(uint32_t dt_us, uint64_t start_tick) {
        assert(open_ && file_);
        static const char magic[8] = { 'R','F','T','R','E','C','0','1' };
        uint8_t hdr[8 + 2 + 2 + 4 + 8];
        std::memcpy(hdr + 0, magic, 8);
        w16(hdr + 8, RFT_VERSION_MAJOR);
        w16(hdr + 10, RFT_VERSION_MINOR);
        w32(hdr + 12, dt_us);
        w64(hdr + 16, start_tick);
        size_t wrote = std::fwrite(hdr, 1, sizeof(hdr), (FILE*)file_);
        return wrote == sizeof(hdr);
    }

    bool RtRecorder::write_record(RecType t, uint64_t tick, const void* data, uint32_t len) {
        assert(open_ && file_);
        uint8_t rec_hdr[1 + 3 + 8 + 4];
        rec_hdr[0] = static_cast<uint8_t>(t);
        rec_hdr[1] = rec_hdr[2] = rec_hdr[3] = 0;
        w64(rec_hdr + 4, tick);
        w32(rec_hdr + 12, len);

        size_t wrote = std::fwrite(rec_hdr, 1, sizeof(rec_hdr), (FILE*)file_);
        if (wrote != sizeof(rec_hdr)) return false;
        if (len > 0 && data) {
            wrote = std::fwrite(data, 1, len, (FILE*)file_);
            if (wrote != len) return false;
        }
        return true;
    }

    bool RtRecorder::append_input(uint64_t tick, const void* data, uint32_t len) {
        if (!open_ || !file_ || (!data && len > 0)) return false;
        return write_record(RecType::INPUT, tick, data, len);
    }

    bool RtRecorder::append_hash(uint64_t tick, uint64_t hash) {
        if (!open_ || !file_) return false;
        uint8_t buf[8]; w64(buf, hash);
        return write_record(RecType::HASH, tick, buf, 8);
    }

    void RtRecorder::end() {
        if (open_ && file_) {
            std::fflush((FILE*)file_);
            std::fclose((FILE*)file_);
        }
        file_ = nullptr; open_ = false;
    }

    // ---------------- Reader ----------------
    RtReplayReader::RtReplayReader() {}
    RtReplayReader::~RtReplayReader() { close(); }

    bool RtReplayReader::open(const std::string& path) {
        close();
#ifdef _MSC_VER
        FILE* f = nullptr; fopen_s(&f, path.c_str(), "rb");
#else
        FILE* f = std::fopen(path.c_str(), "rb");
#endif
        if (!f) return false;
        file_ = f;

        uint8_t hdr[8 + 2 + 2 + 4 + 8];
        if (!read_exact(hdr, sizeof(hdr))) { close(); return false; }
        const char expected_magic[8] = { 'R','F','T','R','E','C','0','1' };
        if (std::memcmp(hdr, expected_magic, 8) != 0) { close(); return false; }
        const uint16_t maj = r16(hdr + 8);
        const uint16_t min = r16(hdr + 10);
        if (maj != RFT_VERSION_MAJOR || min > RFT_VERSION_MINOR) { close(); return false; }
        header_dt_us_ = r32(hdr + 12);
        header_start_tick_ = r64(hdr + 16);
        return true;
    }

    void RtReplayReader::close() {
        if (file_) { std::fclose((FILE*)file_); file_ = nullptr; }
        header_dt_us_ = 0; header_start_tick_ = 0;
    }

    bool RtReplayReader::read_exact(void* dst, size_t nbytes) {
        size_t got = std::fread(dst, 1, nbytes, (FILE*)file_);
        return got == nbytes;
    }

    bool RtReplayReader::next(RecEvent& out) {
        if (!file_) return false;

        uint8_t rec_hdr[1 + 3 + 8 + 4];
        if (!read_exact(rec_hdr, sizeof(rec_hdr))) return false; // EOF OK

        const uint8_t type = rec_hdr[0];
        const uint64_t tick = r64(rec_hdr + 4);
        const uint32_t len = r32(rec_hdr + 12);

        out.type = static_cast<RecType>(type);
        out.tick = tick;
        out.payload.resize(len);

        if (len > 0) {
            if (!read_exact(out.payload.data(), len)) return false;
        }
        return true;
    }

} // namespace RFT
