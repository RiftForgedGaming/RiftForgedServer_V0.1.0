#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
#include <stdexcept>

#pragma pack(push,1)
struct RpakHeader { char magic[4]; uint32_t ver; uint32_t count; uint64_t tocOff; };
struct RpakTocEntry {
    uint16_t type; uint64_t idHash; uint64_t offset; uint32_t sizeU; uint32_t sizeC; uint8_t codec; uint32_t aux;
};
#pragma pack(pop)

inline uint64_t fnv1a64(const char* s) {
    uint64_t h = 1469598103934665603ull; for (; *s; ++s) { h ^= (uint8_t)*s; h *= 1099511628211ull; } return h;
}

class Rpak {
public:
    explicit Rpak(const std::string& path) {
        file_ = std::fopen(path.c_str(), "rb");
        if (!file_) throw std::runtime_error("open fail: " + path);
        RpakHeader h{};
        if (std::fread(&h, sizeof(h), 1, file_) != 1) throw std::runtime_error("bad header");
        if (std::string(h.magic, h.magic + 4) != "RPAK") throw std::runtime_error("bad magic");
        if (h.ver != 1) throw std::runtime_error("unsupported ver");
        std::fseek(file_, (long)h.tocOff, SEEK_SET);
        entries_.reserve(h.count);
        for (uint32_t i = 0; i < h.count; i++) {
            RpakTocEntry e{};
            if (std::fread(&e, sizeof(e), 1, file_) != 1) throw std::runtime_error("toc read fail");
            entries_.push_back(e); map_[e.idHash] = e;
        }
    }
    ~Rpak() { if (file_) std::fclose(file_); }

    bool has(uint64_t id) const { return map_.count(id) > 0; }

    std::vector<uint8_t> read(uint64_t id) const {
        auto it = map_.find(id); if (it == map_.end()) return {};
        const auto& e = it->second;
        std::vector<uint8_t> buf(e.sizeC);
        std::fseek(file_, (long)e.offset, SEEK_SET);
        if (std::fread(buf.data(), 1, buf.size(), file_) != buf.size()) return {};
        // add zstd/lz4 decode here when codec!=0
        return buf;
    }
private:
    FILE* file_{ nullptr };
    std::unordered_map<uint64_t, RpakTocEntry> map_;
    std::vector<RpakTocEntry> entries_;
};
