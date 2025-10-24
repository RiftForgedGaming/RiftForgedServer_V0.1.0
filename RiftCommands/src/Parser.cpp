// RiftCommands.cpp : Defines the functions for the static library.
//

#include "pch.h"
#include "../include/RiftCommands/Parser.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <unordered_map>

// small helpers
namespace {
    static inline std::string ltrim(std::string s) {
        size_t i = 0; while (i < s.size() && std::isspace((unsigned char)s[i])) ++i; s.erase(0, i); return s;
    }
    static inline std::string rtrim(std::string s) {
        size_t i = s.size(); while (i && std::isspace((unsigned char)s[i - 1])) --i; s.resize(i); return s;
    }
    static inline std::string trim(std::string s) { return rtrim(ltrim(std::move(s))); }

    static inline std::string tolower_copy(std::string s) {
        for (char& c : s) c = (char)std::tolower((unsigned char)c);
        return s;
    }

    // Tokenize supporting quotes: "a b", 'a b', and unquoted
    static std::vector<std::string> tokenize(const std::string& line) {
        std::vector<std::string> out;
        const char* p = line.c_str();
        const char* e = p + line.size();
        while (p < e) {
            while (p < e && std::isspace((unsigned char)*p)) ++p;
            if (p >= e) break;

            if (*p == '"' || *p == '\'') {
                char q = *p++;
                std::string t;
                while (p < e && *p != q) { t.push_back(*p++); }
                if (p < e && *p == q) ++p; // consume quote
                out.push_back(std::move(t));
            }
            else {
                std::string t;
                while (p < e && !std::isspace((unsigned char)*p)) { t.push_back(*p++); }
                out.push_back(std::move(t));
            }
        }
        return out;
    }

    // Build a key->value map from tokens; supports:
    // --key=value  | --key value  | key=value
    static std::unordered_map<std::string, std::string>
        kv_from_tokens(const std::vector<std::string>& toks, size_t startIdx)
    {
        std::unordered_map<std::string, std::string> m;
        for (size_t i = startIdx; i < toks.size(); ++i) {
            std::string t = toks[i];
            std::string key, val;

            if (t.rfind("--", 0) == 0) t.erase(0, 2);           // strip leading --
            // split on '=' if present
            auto eq = t.find('=');
            if (eq != std::string::npos) {
                key = tolower_copy(trim(t.substr(0, eq)));
                val = trim(t.substr(eq + 1));
            }
            else {
                key = tolower_copy(trim(t));
                // if next token exists and isn't another --flag, consume as value
                if (i + 1 < toks.size() && !(toks[i + 1].size() >= 2 && toks[i + 1][0] == '-' && toks[i + 1][1] == '-')) {
                    val = toks[i + 1];
                    ++i;
                }
                else {
                    val = "1"; // presence-only flag => "1"
                }
            }
            if (!key.empty()) m[key] = val;
        }
        return m;
    }

    static inline bool parse_u32(const std::string& s, uint32_t& v) {
        char* end = nullptr; unsigned long x = std::strtoul(s.c_str(), &end, 10);
        if (end == s.c_str() || *end != '\0') return false;
        v = (uint32_t)x; return true;
    }
    static inline bool parse_u16(const std::string& s, uint16_t& v) {
        uint32_t u; if (!parse_u32(s, u)) return false; v = (uint16_t)u; return true;
    }
    static inline bool parse_f32(const std::string& s, float& v) {
        char* end = nullptr; float x = std::strtof(s.c_str(), &end);
        if (end == s.c_str() || *end != '\0') return false;
        v = x; return true;
    }
    static inline bool parse_boolish(const std::string& s, bool& v) {
        std::string t = tolower_copy(trim(s));
        if (t == "1" || t == "true" || t == "yes" || t == "on") { v = true;  return true; }
        if (t == "0" || t == "false" || t == "no" || t == "off") { v = false; return true; }
        return false;
    }

    // pos fields: x/y/z OR posx/posy/posz OR px/py/pz OR pos="x,y,z"
    static void fill_pos_from_map(const std::unordered_map<std::string, std::string>& m,
        RiftAPI::Vec3& outPos)
    {
        auto getf = [&](const char* k, float& dst) {
            auto it = m.find(k);
            if (it != m.end()) { float v; if (parse_f32(it->second, v)) dst = v; }
            };
        getf("x", outPos.x);  getf("y", outPos.y);  getf("z", outPos.z);
        getf("px", outPos.x);  getf("py", outPos.y);  getf("pz", outPos.z);
        getf("posx", outPos.x); getf("posy", outPos.y); getf("posz", outPos.z);

        auto it = m.find("pos");
        if (it != m.end()) {
            float x = outPos.x, y = outPos.y, z = outPos.z;
            std::stringstream ss(it->second);
            std::string a, b, c;
            if (std::getline(ss, a, ',') && std::getline(ss, b, ',') && std::getline(ss, c, ',')) {
                float tx, ty, tz;
                if (parse_f32(trim(a), tx)) x = tx;
                if (parse_f32(trim(b), ty)) y = ty;
                if (parse_f32(trim(c), tz)) z = tz;
                outPos = { x,y,z };
            }
        }
    }

    static std::vector<RF::EntityID> parse_ids_csv(const std::string& s) {
        std::vector<RF::EntityID> out;
        std::stringstream ss(s);
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            uint32_t u; if (parse_u32(trim(tok), u)) { RF::EntityID id{}; id.v = u; out.push_back(id); }
        }
        return out;
    }

} // anon

namespace riftcmd {

    bool parseTextLine(const std::string& lineRaw, Command& out)
    {
        std::string line = trim(lineRaw);
        if (line.empty()) return false;
        if (!line.empty() && (line[0] == '#' || (line.size() >= 2 && line[0] == '/' && line[1] == '/')))
            return false; // comment

        auto toks = tokenize(line);
        if (toks.empty()) return false;

        std::string cmd = tolower_copy(toks[0]);
        auto kv = kv_from_tokens(toks, 1);

        // helpers to fetch fields with defaults
        auto get_u32 = [&](const char* k, uint32_t def)->uint32_t {
            auto it = kv.find(k); if (it == kv.end()) return def;
            uint32_t v; return parse_u32(it->second, v) ? v : def;
            };
        auto get_u16 = [&](const char* k, uint16_t def)->uint16_t {
            auto it = kv.find(k); if (it == kv.end()) return def;
            uint16_t v; return parse_u16(it->second, v) ? v : def;
            };
        auto get_f32 = [&](const char* k, float def)->float {
            auto it = kv.find(k); if (it == kv.end()) return def;
            float v; return parse_f32(it->second, v) ? v : def;
            };
        auto get_str = [&](const char* k, const std::string& def)->std::string {
            auto it = kv.find(k); return it == kv.end() ? def : it->second;
            };
        auto has = [&](const char* k)->bool { return kv.find(k) != kv.end(); };

        // Normalize synonyms for clarity
        if (cmd == "wave-start" || cmd == "wavestart") cmd = "wave_start";
        if (cmd == "wave-stop" || cmd == "wavestop")  cmd = "wave_stop";

        // -------- commands ----------
        if (cmd == "spawn") {
            Command c; c.op = Op::Spawn;

            // archetype: --arch / --archetype
            uint32_t arch = get_u32("arch", get_u32("archetype", 0));
            c.spawn.archetype = (RF::ArchetypeID)arch;

            // pos
            fill_pos_from_map(kv, c.spawn.pos);

            // yaw (radians). If yaw_deg present, convert.
            float yaw = get_f32("yaw", 0.f);
            if (has("yaw_deg")) { yaw = get_f32("yaw_deg", 0.f) * 3.1415926535f / 180.f; }
            c.spawn.yaw = yaw;

            // team/owner
            c.spawn.team = get_u16("team", 0);
            c.spawn.owner = get_u32("owner", 0);

            // ai preset & tag
            c.spawn.aiPreset = get_str("aipreset", "");
            c.spawn.tag = get_str("tag", "");

            // shape / count / life
            c.spawn.radius = get_f32("radius", get_f32("r", 0.f));
            c.spawn.count = get_u32("count", 1);
            c.spawn.lifespanSec = get_f32("life", get_f32("lifespan", 0.f));

            out = std::move(c);
            return true;
        }

        if (cmd == "despawn") {
            Command c; c.op = Op::Despawn;
            c.despawn.tag = get_str("tag", "");
            if (has("ids")) c.despawn.ids = parse_ids_csv(get_str("ids", ""));
            out = std::move(c);
            return true;
        }

        if (cmd == "killall" || cmd == "kill_all") {
            Command c; c.op = Op::KillAll;
            out = std::move(c);
            return true;
        }

        if (cmd == "teleport" || cmd == "tp") {
            Command c; c.op = Op::Teleport;
            // id
            uint32_t idu = get_u32("id", 0);
            c.teleport.id.v = idu;
            // pos + yaw
            fill_pos_from_map(kv, c.teleport.pos);
            float yaw = get_f32("yaw", 0.f);
            if (has("yaw_deg")) yaw = get_f32("yaw_deg", 0.f) * 3.1415926535f / 180.f;
            c.teleport.yaw = yaw;

            out = std::move(c);
            return true;
        }

        if (cmd == "wave_start") {
            Command c; c.op = Op::WaveStart;
            c.waveStart.tag = get_str("tag", "");

            uint32_t arch = get_u32("arch", get_u32("archetype", 0));
            c.waveStart.archetype = (RF::ArchetypeID)arch;

            fill_pos_from_map(kv, c.waveStart.pos);
            c.waveStart.radius = get_f32("radius", get_f32("r", 0.f));
            c.waveStart.team = get_u16("team", 0);
            c.waveStart.aiPreset = get_str("aipreset", "");
            c.waveStart.count = get_u32("count", 1);
            c.waveStart.intervalSec = get_f32("interval", get_f32("dt", 3.f));
            c.waveStart.bursts = get_u32("bursts", 1);

            out = std::move(c);
            return true;
        }

        if (cmd == "wave_stop") {
            Command c; c.op = Op::WaveStop;
            c.waveStart.tag = get_str("tag", "");
            out = std::move(c);
            return true;
        }

        // Unknown
        return false;
    }

} // namespace riftcmd
