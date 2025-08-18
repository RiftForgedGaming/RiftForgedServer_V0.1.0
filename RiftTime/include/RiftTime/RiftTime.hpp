// =========================== RiftTime.hpp ===========================
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>

namespace RFT {

    // Versioning for the replay file format
    static constexpr uint16_t RFT_VERSION_MAJOR = 1;
    static constexpr uint16_t RFT_VERSION_MINOR = 0;

    // ---- Fixed-step tick clock ----
    class RtClock {
    public:
        RtClock() = default;
        void   init(uint32_t dt_us, uint64_t start_tick = 0) { dt_us_ = dt_us; tick_ = start_tick; }
        void   reset(uint64_t start_tick = 0) { tick_ = start_tick; }
        void   step() { ++tick_; }
        uint64_t tick() const { return tick_; }
        uint32_t dt_us() const { return dt_us_; }
    private:
        uint64_t tick_ = 0;
        uint32_t dt_us_ = 8333; // ~120 Hz default
    };

    // ---- Hashing (FNV-1a 64 for determinism-friendly speed) ----
    struct RtHasher {
        void reset() { h_ = 1469598103934665603ull; }
        RtHasher() { reset(); }
        void add_bytes(const void* data, size_t len);
        void add_u64(uint64_t v);
        void add_u32(uint32_t v);
        void add_f32(float f);
        uint64_t finish() const { return h_; }
    private:
        uint64_t h_;
    };

    inline uint64_t hash64(const void* data, size_t len) { RtHasher h; h.add_bytes(data, len); return h.finish(); }

    // ---- Replay I/O (binary, little-endian) ----
    // File layout:
    //  Header {
    //    char     magic[8] = "RFTREC01";
    //    u16      ver_major, ver_minor;
    //    u32      dt_us;         // fixed step in microseconds
    //    u64      start_tick;
    //  }
    //  Then a sequence of Records:
    //  Record {
    //    u8  type;  // 1 = INPUT, 2 = HASH
    //    u8  _pad[3];
    //    u64 tick;
    //    u32 len;  // for INPUT: payload bytes; for HASH: must be 8
    //    u8  data[len]; // for HASH: 8-byte little-endian hash
    //  }

    enum class RecType : uint8_t { INPUT = 1, HASH = 2 };

    class RtRecorder {
    public:
        RtRecorder();
        ~RtRecorder();

        bool begin(const std::string& path, uint32_t dt_us, uint64_t start_tick = 0);
        bool append_input(uint64_t tick, const void* data, uint32_t len);
        bool append_hash(uint64_t tick, uint64_t hash);
        void end();

        bool is_open() const { return open_; }

    private:
        bool write_header(uint32_t dt_us, uint64_t start_tick);
        bool write_record(RecType t, uint64_t tick, const void* data, uint32_t len);

        void* file_ = nullptr; // FILE*
        bool  open_ = false;
    };

    struct RecEvent {
        RecType  type;
        uint64_t tick;
        std::vector<uint8_t> payload; // for HASH, payload.size()==8 (little-endian u64)
    };

    class RtReplayReader {
    public:
        RtReplayReader();
        ~RtReplayReader();

        bool open(const std::string& path);
        void close();

        // returns false on EOF or error
        bool next(RecEvent& out);

        uint32_t dt_us() const { return header_dt_us_; }
        uint64_t start_tick() const { return header_start_tick_; }

    private:
        bool read_exact(void* dst, size_t nbytes);
        void* file_ = nullptr; // FILE*
        uint32_t header_dt_us_ = 0;
        uint64_t header_start_tick_ = 0;
    };

} // namespace RFT
