// RiftTestClient.cpp — Minimal 2D client (SDL) using RWire for C2S + manual S2C decode
// Build: VS2022 (/std:c++20)

#define NOMINMAX
#define SDL_MAIN_HANDLED

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <SDL2/SDL.h>

// ── RiftNet client (C API) + logging/timer
#include "../RiftNet/include/RiftNet/RiftClient.hpp"
#include "../RiftNet/utilities/Logger/Logger.hpp"
#include "../RiftNet/utilities/TimerResolution/TimerResolution.hpp"

// IMPORTANT: do NOT include the S2C dispatcher .cpp here; we hand-decode S2C frames.
// #include "../RiftHandler/include/net/Wire_Dispatch_Client.hpp"

// C2S message defs
#include "../RiftHandler/src/core/c2s_messages/c2s_messages.hpp"

// RWire core + canonical pack bridge + client C2S shims (defines ToKind<> + PackBody(...))
#include "../RiftHandler/src/core/serialization/rfh_wire_core.hpp"
#include "../RiftHandler/src/core/serialization/rfh_pack_bridge.hpp"
#include "../RiftHandler/src/core/serialization/client_c2s_pack_shims.hpp"

// Optional single-header decode helpers (we hand-decode snapshot anyway)
#include "../RiftSyncServer/src/core/Server/RFH_Wire_Decode/rfh_wire_decode.hpp"

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// ─────────────────────────────────────────────────────────────
// Legacy RFH header (fallback parsing only)
#pragma pack(push, 1)
struct WireHeaderRFH_Legacy {
    uint32_t magic;   // 0x01484652 ('RFH' + 0x01)
    uint16_t version; // 1
    uint16_t kind;    // historically could pack channel/type
    uint32_t payload; // payload size
};
#pragma pack(pop)

static constexpr uint32_t RFH_MAGIC = 0x01484652u;

// Minimal transform container for rendering
struct MiniT { float px{}, py{}, pz{}, yaw{}; };

// Token bucket for input rate-limit
struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 4.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    bool consume(double n = 1.0) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        tokens = std::min(burst, tokens + dt * rate_per_s);
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

struct ClientState {
    RiftClientHandle handle = nullptr;
    std::atomic<bool> connected{ false };

    std::mutex inbox_mtx;
    std::vector<std::vector<uint8_t>> inbox;

    std::unordered_map<uint32_t, MiniT> entities;
    std::atomic<uint32_t> my_entity_id{ 0 };

    TokenBucket send_limiter;
    uint32_t input_seq{ 0 };
};

// Pack to wire + send (uses the canonical pack bridge via RiftHandler::Pack)
template<class Msg>
bool pack_and_send(RiftClientHandle h, const Msg& m) {
    if (!h) return false;
    std::vector<uint8_t> out; out.reserve(128);
    ::RiftHandler::Pack(out, m); // writes 3-field RFH header + payload
    if (out.empty()) return false;
    rift_client_send(h, out.data(), static_cast<uint32_t>(out.size()));
    return true;
}

// ── header parsing helpers

struct ParsedHeader {
    bool ok = false;
    uint16_t kind = 0, version = 0;
    uint32_t length = 0;
    size_t   body_off = 0;
};

static inline uint16_t le16(const uint8_t* p) {
    return (uint16_t)p[0] | (uint16_t(p[1]) << 8);
}
static inline uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// one-time hexdump if header still can’t be parsed (to diagnose)
static void HexdumpOnce(const uint8_t* data, size_t len, const char* tag) {
    static bool dumped = false;
    if (dumped) return;
    dumped = true;
    char line[256];
    size_t n = (len < 32 ? len : 32);
    int off = 0;
    off += std::snprintf(line + off, sizeof(line) - off, "%s first %u bytes: ", tag, (unsigned)n);
    for (size_t i = 0; i < n && off < (int)sizeof(line) - 3; ++i) {
        off += std::snprintf(line + off, sizeof(line) - off, "%02X ", (unsigned)data[i]);
    }
    RF_NETWORK_DEBUG("{}", line);
}

// Try: new 3-field header (kind:u16, version:u16, length:u32), then legacy magic as fallback.
static ParsedHeader TryParseHeaderBoth(const uint8_t* data, size_t len) {
    ParsedHeader ph;

    // 1) New 3-field header (8 bytes)
    if (len >= 8) {
        const uint16_t kind = le16(data + 0);
        const uint16_t version = le16(data + 2);
        const uint32_t length = le32(data + 4);

        if (version == 1 && (8ull + (uint64_t)length) <= (uint64_t)len) {
            ph.ok = true;
            ph.kind = kind;
            ph.version = version;
            ph.length = length;
            ph.body_off = 8;
            return ph;
        }
    }

    // 2) Legacy 12-byte header with magic 0x01484652 ('RFH'+0x01)
    if (len >= 12) {
        const uint32_t magic = le32(data + 0);
        const uint16_t version = le16(data + 4);
        const uint16_t kind = le16(data + 6);
        const uint32_t payload = le32(data + 8);
        if (magic == RFH_MAGIC && (12ull + (uint64_t)payload) <= (uint64_t)len) {
            ph.ok = true;
            ph.kind = kind;
            ph.version = version;
            ph.length = payload;
            ph.body_off = 12;
            return ph;
        }
    }

    HexdumpOnce(data, len, "[ParseHeaderFail]");
    return ph;
}

static void OnClientEvent(const RiftEvent* ev, void* user) {
    auto* st = static_cast<ClientState*>(user);
    if (!ev || !st) return;

    switch (ev->type) {
    case RIFT_EVENT_CLIENT_CONNECTED:
        RF_NETWORK_INFO("Client connected.");
        st->connected.store(true, std::memory_order_release);
        break;

    case RIFT_EVENT_CLIENT_DISCONNECTED:
        RF_NETWORK_INFO("Client disconnected.");
        st->connected.store(false, std::memory_order_release);
        break;

    case RIFT_EVENT_PACKET_RECEIVED: {
        const RiftPacket& p = ev->data.packet;
        if (p.size == 0 || !p.data) break;
        std::lock_guard<std::mutex> lk(st->inbox_mtx);
        st->inbox.emplace_back(p.data, p.data + p.size);
        break;
    }
    default: break;
    }
}

// Snapshot payload decoder (18 + N * 22 layout)
static bool DecodeS2CSnapshotBody(const uint8_t* body, size_t blen,
    std::unordered_map<uint32_t, MiniT>& out_map) {
    if (blen < 18) return false;
    const uint16_t count = *reinterpret_cast<const uint16_t*>(body + 16);
    const size_t need = 18u + size_t(count) * 22u;
    if (blen < need) return false;

    out_map.clear();
    const uint8_t* p = body + 18;
    for (uint16_t i = 0; i < count; ++i, p += 22) {
        uint32_t id; float px, py, pz, yaw;
        std::memcpy(&id, p + 0, 4);
        std::memcpy(&px, p + 4, 4);
        std::memcpy(&py, p + 8, 4);
        std::memcpy(&pz, p + 12, 4);
        std::memcpy(&yaw, p + 16, 4);
        out_map[id] = MiniT{ px, py, pz, yaw };
    }
    return true;
}

// Drain + decode frames
static void DrainAndDecode(ClientState& st) {
    std::vector<std::vector<uint8_t>> local;
    {
        std::lock_guard<std::mutex> lk(st.inbox_mtx);
        local.swap(st.inbox);
    }

    for (auto& frame : local) {
        auto ph = TryParseHeaderBoth(frame.data(), frame.size());
        if (!ph.ok) {
            RF_NETWORK_DEBUG("Non-RFH packet of {} bytes (ignored).",
                static_cast<unsigned>(frame.size()));
            continue;
        }

        RF_NETWORK_DEBUG("[RX] ver={} kind=0x{:04X} payload={}",
            static_cast<unsigned>(ph.version),
            static_cast<unsigned>(ph.kind),
            static_cast<unsigned>(ph.length));

        const auto kind_enum = static_cast<RWire::Kind>(ph.kind);
        const uint8_t* body = frame.data() + ph.body_off;
        const size_t   blen = ph.length;

        // JOIN_SUCCESS?
        if (kind_enum == RWire::Kind::S2C_JoinSuccess) {
            if (blen >= 4) {
                uint32_t assigned{};
                std::memcpy(&assigned, body + 0, 4);
                st.my_entity_id.store(assigned, std::memory_order_release);
                RF_NETWORK_INFO("[JOIN_SUCCESS] assigned_player_id={}",
                    static_cast<unsigned>(assigned));
            }
            continue;
        }

        // SNAPSHOT?
        if (kind_enum == RWire::Kind::S2C_Snapshot) {
            std::unordered_map<uint32_t, MiniT> tmp;
            if (!DecodeS2CSnapshotBody(body, blen, tmp)) {
                RF_NETWORK_DEBUG("Snapshot decode failed ({} bytes).",
                    static_cast<unsigned>(blen));
                continue;
            }
            st.entities.swap(tmp);
            RF_NETWORK_DEBUG("[SNAPSHOT] ents={}",
                static_cast<unsigned>(st.entities.size()));
            continue;
        }

        // PONG? (cts, sts: uint64_t)
        if (kind_enum == RWire::Kind::S2C_Pong) {
            if (blen >= 16) {
                uint64_t cts{}, sts{};
                std::memcpy(&cts, body + 0, 8);
                std::memcpy(&sts, body + 8, 8);
                RF_NETWORK_DEBUG("[PONG] cts={} sts={}",
                    static_cast<unsigned long long>(cts),
                    static_cast<unsigned long long>(sts));
            }
            continue;
        }
    }
}

// Render: simple top-down (Z is up → draw XY)
static void Render(SDL_Renderer* R, const ClientState& st, int W, int H, float ppu) {
    SDL_SetRenderDrawColor(R, 10, 12, 14, 255);
    SDL_RenderClear(R);

    SDL_SetRenderDrawColor(R, 40, 40, 40, 255);
    int cx = W / 2, cy = H / 2;
    SDL_RenderDrawLine(R, 0, cy, W, cy);
    SDL_RenderDrawLine(R, cx, 0, cx, H);

    const uint32_t mine = st.my_entity_id.load(std::memory_order_acquire);
    for (const auto& kv : st.entities) {
        const uint32_t id = kv.first;
        const MiniT& t = kv.second;
        const int x = cx + int(t.px * ppu);
        const int y = cy - int(t.py * ppu);

        if (id == mine) SDL_SetRenderDrawColor(R, 255, 230, 120, 255);
        else            SDL_SetRenderDrawColor(R, 180, 220, 255, 255);

        SDL_Rect r{ x - 3, y - 3, 6, 6 };
        SDL_RenderFillRect(R, &r);
    }
    SDL_RenderPresent(R);
}

// ─────────────────────────────────────────────────────────────
// JOIN / PING / MOVEMENT
static void SendJoinOnce(ClientState& st,
    std::string_view character_uuid = "00000000-0000-0000-0000-000000000000",
    std::string_view username = "TestClient")
{
    static bool sent = false;
    if (sent || !st.connected.load(std::memory_order_acquire)) return;

    C2S::JoinRequestMsg join{};
    const uint64_t now_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    join.client_timestamp_ms = now_ms;

    std::memset(join.character_id_to_load, 0, sizeof(join.character_id_to_load));
    if (!character_uuid.empty()) {
        const size_t n = std::min<size_t>(character_uuid.size(), sizeof(join.character_id_to_load));
        std::memcpy(join.character_id_to_load, character_uuid.data(), n);
    }
    std::memset(join.username, 0, sizeof(join.username));
    if (!username.empty()) {
        const size_t n = std::min<size_t>(username.size(), sizeof(join.username) - 1);
        std::memcpy(join.username, username.data(), n);
    }

    (void)pack_and_send(st.handle, join);
    RF_NETWORK_INFO("JoinRequestMsg sent (uuid='{}', user='{}')",
        std::string(character_uuid), std::string(username));
    sent = true;
}

static void SendPing(ClientState& st) {
    C2S::PingMsg ping{};
    ping.client_timestamp_ms = static_cast<uint64_t>(SDL_GetTicks64());
    (void)pack_and_send(st.handle, ping);
}

static void SendMovement(ClientState& st, float strafe, float forward, float yawDir) {
    // Schema uses vectors; populate explicitly (Z up → forward on +Y).
    C2S::MovementInputMsg m{};
    m.client_timestamp_ms = static_cast<uint64_t>(SDL_GetTicks64());
    m.input_sequence = ++st.input_seq;
    m.local_direction_intent.x = -strafe;   // A/D
    m.local_direction_intent.y = forward;  // W/S
    m.local_direction_intent.z = 0.0f;
    m.aim_direction.x = 0.0f; m.aim_direction.y = 1.0f; m.aim_direction.z = 0.0f;
    m.is_sprinting = false; m.is_jumping = false; m.is_crouching = false; m.stance = 0;

    const bool ok1 = pack_and_send(st.handle, m);
    RF_NETWORK_DEBUG("[TX Move] s={} f={} yawDir={} seq={} (ok={})",
        strafe, forward, yawDir, m.input_sequence, ok1 ? 1 : 0);

    if (yawDir != 0.0f) {
        C2S::TurnIntentMsg t{};
        t.client_timestamp_ms = static_cast<uint64_t>(SDL_GetTicks64());
        t.turn_delta_degrees = 10.0f * yawDir; // small per-press step
        (void)pack_and_send(st.handle, t);
        RF_NETWORK_DEBUG("[TX Turn] ddeg={}", t.turn_delta_degrees);
    }
}

// ─────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    using namespace std::chrono_literals;

    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);

    const char* host = (argc > 1) ? argv[1] : "127.0.0.1";
    const uint16_t port = 8888;

    ClientState st;
    st.send_limiter.rate_per_s = 30.0;
    st.send_limiter.burst = 8.0;

    // Bring up Rift client
    RiftClientConfig cfg{};
    cfg.event_callback = &OnClientEvent;
    cfg.user_data = &st;
    st.handle = rift_client_create(&cfg);
    if (!st.handle) { std::cerr << "rift_client_create failed\n"; return 1; }

    if (rift_client_connect(st.handle, host, port) != RIFT_SUCCESS) {
        std::cerr << "connect failed to " << host << ":" << port << "\n";
        rift_client_destroy(st.handle);
        return 2;
    }
    std::cout << "Connecting to " << host << ":" << port << " ...\n";
    while (!st.connected.load(std::memory_order_acquire)) std::this_thread::sleep_for(10ms);
    std::cout << "Connected.\n";

    // Send Join (once)
    SendJoinOnce(st, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "brinn");

    // SDL2
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        rift_client_destroy(st.handle);
        return 3;
    }

    const int W = 1024, H = 768;
    SDL_Window* win = SDL_CreateWindow("RiftTestClient — 2D (RWire, Z-up, WASD+QE)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, SDL_WINDOW_SHOWN);
    SDL_Renderer* rnd = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!win || !rnd) {
        std::cerr << "SDL window/renderer failed\n";
        if (rnd) SDL_DestroyRenderer(rnd);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        rift_client_destroy(st.handle);
        return 4;
    }

    bool running = true;
    const float ppu = 50.0f;

    bool keyW = false, keyA = false, keyS = false, keyD = false, keyQ = false, keyE = false;
    auto lastPing = std::chrono::steady_clock::now();

    auto clamp1 = [](float v) { return (v < -1.f) ? -1.f : (v > 1.f) ? 1.f : v; };

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)) {
                const bool down = (e.type == SDL_KEYDOWN);
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE: if (down) running = false; break;
                case SDLK_w: keyW = down; break;
                case SDLK_a: keyA = down; break;
                case SDLK_s: keyS = down; break;
                case SDLK_d: keyD = down; break;
                case SDLK_q: keyQ = down; break;
                case SDLK_e: keyE = down; break;
                default: break;
                }
            }
        }

        // Drain network → my EID + snapshots + pongs
        DrainAndDecode(st);

        // keepalive ping every ~2s
        auto now = std::chrono::steady_clock::now();
        if (now - lastPing > 2s) { SendPing(st); lastPing = now; }

        // Compose input (Z up → forward on +Y)
        float strafe = 0.f, forward = 0.f, yawDir = 0.f;
        if (keyW) forward += 1.f;
        if (keyS) forward -= 1.f;
        if (keyD) strafe -= 1.f;
        if (keyA) strafe += 1.f;
        if (keyQ) yawDir += 1.f;   // left
        if (keyE) yawDir -= 1.f;   // right
        strafe = clamp1(strafe);
        forward = clamp1(forward);
        yawDir = clamp1(yawDir);

        if ((strafe || forward || yawDir) && st.send_limiter.consume(1.0)) {
            SendMovement(st, strafe, forward, yawDir);
        }

        Render(rnd, st, W, H, ppu);
    }

    SDL_DestroyRenderer(rnd);
    SDL_DestroyWindow(win);
    SDL_Quit();

    rift_client_disconnect(st.handle);
    rift_client_destroy(st.handle);
    std::cout << "Bye.\n";
    return 0;
}
