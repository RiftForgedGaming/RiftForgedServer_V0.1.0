// RiftForgedClient3D — SDL2 + bgfx + RWire networking (Join/Ping/Move/Turn)
// Build: VS2022 (/std:c++20), vcpkg: sdl2 bgfx[bimg,tools] spdlog
#define NOMINMAX
#define SDL_MAIN_HANDLED

#include <sdl2/SDL.h>
#include <sdl2/SDL_syswm.h>
#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <bx/math.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// ---------- RiftNet / RFH includes (adjust paths to your tree) ----------
#include "../RiftNet/include/RiftNet/RiftClient.hpp"
#include "../RiftNet/utilities/Logger/Logger.hpp"
#include "../RiftNet/utilities/TimerResolution/TimerResolution.hpp"

#include "../RiftHandler/src/core/c2s_messages/c2s_messages.hpp"
#include "../RiftHandler/src/core/serialization/rfh_wire_core.hpp"
#include "../RiftHandler/src/core/serialization/rfh_pack_bridge.hpp"
#include "../RiftHandler/src/core/serialization/client_c2s_pack_shims.hpp"
#include "../RiftSyncServer/src/core/Server/RFH_Wire_Decode/rfh_wire_decode.hpp"

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// ---------- tiny helpers ----------
static inline uint16_t rd16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
static inline uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
static inline uint16_t le16(const uint8_t* p) { return rd16(p); }
static inline uint32_t le32(const uint8_t* p) { return rd32(p); }

#pragma pack(push,1)
struct WireHeaderRFH_Legacy { uint32_t magic; uint16_t version; uint16_t kind; uint32_t payload; };
#pragma pack(pop)
static constexpr uint32_t RFH_MAGIC = 0x01484652u;

struct ParsedHeader {
    bool ok = false; uint16_t kind = 0, version = 0; uint32_t length = 0; size_t body_off = 0;
};
static ParsedHeader TryParseHeaderBoth(const uint8_t* data, size_t len) {
    ParsedHeader ph;
    if (len >= 8) {
        uint16_t kind = le16(data + 0), ver = le16(data + 2); uint32_t l = le32(data + 4);
        if (ver == 1 && 8ull + l <= len) { ph = { true,kind,ver,l,8 }; return ph; }
    }
    if (len >= 12) {
        uint32_t magic = le32(data + 0); uint16_t ver = le16(data + 4);
        uint16_t kind = le16(data + 6);  uint32_t l = le32(data + 8);
        if (magic == RFH_MAGIC && 12ull + l <= len) { ph = { true,kind,ver,l,12 }; return ph; }
    }
    return ph;
}

// Minimal entity state we need for HUD & inputs
struct MiniT { float px{}, py{}, pz{}, yaw{}; uint8_t hp{}, will{}; };

struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 8.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    bool consume(double n = 1.0) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count(); last = now;
        tokens = std::min(burst, tokens + dt * rate_per_s);
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

struct NetState {
    RiftClientHandle h = nullptr;
    std::atomic<bool> connected{ false };

    std::mutex inbox_mtx;
    std::vector<std::vector<uint8_t>> inbox;

    // live world
    std::unordered_map<uint32_t, MiniT> ents;
    std::atomic<uint32_t> my_id{ 0 };

    // stats
    std::atomic<double> rtt_ms{ -1.0 };
    std::atomic<uint32_t> snaps_this_sec{ 0 };
    uint32_t snaps_last_sec{ 0 };
    std::chrono::steady_clock::time_point sec_tick = std::chrono::steady_clock::now();

    // input
    TokenBucket sendLimiter;
    uint32_t input_seq{ 0 };
};

// ---------- decode of S2C_Snapshot body (18 + N*22) ----------
static bool DecodeSnapshot(const uint8_t* body, size_t blen,
    std::unordered_map<uint32_t, MiniT>& out_map) {
    if (blen < 18) return false;
    const uint16_t count = *reinterpret_cast<const uint16_t*>(body + 16);
    const size_t need = 18u + size_t(count) * 22u;
    if (blen < need) return false;

    out_map.clear();
    const uint8_t* p = body + 18;
    for (uint16_t i = 0; i < count; ++i, p += 22) {
        uint32_t id; float px, py, pz, yaw; uint16_t anim16;
        std::memcpy(&id, p + 0, 4);
        std::memcpy(&px, p + 4, 4);
        std::memcpy(&py, p + 8, 4);
        std::memcpy(&pz, p + 12, 4);
        std::memcpy(&yaw, p + 16, 4);
        std::memcpy(&anim16, p + 20, 2);
        out_map[id] = MiniT{ px,py,pz,yaw, uint8_t(anim16 >> 8), uint8_t(anim16 & 0xFF) };
    }
    return true;
}

// ---------- RWire event callback ----------
static void OnClientEvent(const RiftEvent* ev, void* user) {
    auto* st = static_cast<NetState*>(user);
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
        if (p.size && p.data) {
            std::lock_guard<std::mutex> lk(st->inbox_mtx);
            st->inbox.emplace_back(p.data, p.data + p.size);
        }
        break;
    }
    default: break;
    }
}

template<class Msg>
static void PackSend(RiftClientHandle h, const Msg& m) {
    std::vector<uint8_t> out; out.reserve(128);
    ::RiftHandler::Pack(out, m);
    if (!out.empty()) rift_client_send(h, out.data(), (uint32_t)out.size());
}

// ---------- simple C2S helpers ----------
static void SendJoinOnce(NetState& st, std::string_view uuid, std::string_view user) {
    static bool sent = false; if (sent || !st.connected.load()) return;
    C2S::JoinRequestMsg j{};
    const uint64_t now_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    j.client_timestamp_ms = now_ms;
    std::memset(j.character_id_to_load, 0, sizeof(j.character_id_to_load));
    std::memcpy(j.character_id_to_load, uuid.data(), std::min(uuid.size(), sizeof(j.character_id_to_load)));
    std::memset(j.username, 0, sizeof(j.username));
    std::memcpy(j.username, user.data(), std::min(user.size(), sizeof(j.username) - 1));
    PackSend(st.h, j);
    RF_NETWORK_INFO("JoinRequest sent user='{}' uuid='{}'", std::string(user), std::string(uuid));
    sent = true;
}

static void SendPing(NetState& st) {
    C2S::PingMsg p{}; p.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); PackSend(st.h, p);
}
static void SendMovement(NetState& st, float strafe, float forward, float yawDir) {
    C2S::MovementInputMsg m{};
    m.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    m.input_sequence = ++st.input_seq;
    m.local_direction_intent = { -strafe, forward, 0.0f }; // Z-up: forward +Y
    m.aim_direction = { 0,1,0 };
    m.is_sprinting = false; m.is_jumping = false; m.is_crouching = false; m.stance = 0;
    PackSend(st.h, m);
    if (yawDir != 0.0f) {
        C2S::TurnIntentMsg t{}; t.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
        t.turn_delta_degrees = 5.0f * yawDir; PackSend(st.h, t);
    }
}

// ---------- drain + decode, update stats ----------
static void NetDrainAndDecode(NetState& st) {
    // per-second snapshot counter
    auto now = std::chrono::steady_clock::now();
    if (now - st.sec_tick >= std::chrono::seconds(1)) {
        st.snaps_last_sec = st.snaps_this_sec.exchange(0);
        st.sec_tick = now;
    }

    std::vector<std::vector<uint8_t>> local;
    { std::lock_guard<std::mutex> lk(st.inbox_mtx); local.swap(st.inbox); }

    for (auto& frame : local) {
        auto ph = TryParseHeaderBoth(frame.data(), frame.size());
        if (!ph.ok) continue;
        const auto kind = (RWire::Kind)ph.kind;
        const uint8_t* body = frame.data() + ph.body_off;
        const size_t blen = ph.length;

        if (kind == RWire::Kind::S2C_JoinSuccess) {
            if (blen >= 4) { uint32_t id{}; std::memcpy(&id, body, 4); st.my_id.store(id); }
            continue;
        }
        if (kind == RWire::Kind::S2C_Snapshot) {
            std::unordered_map<uint32_t, MiniT> tmp;
            if (DecodeSnapshot(body, blen, tmp)) {
                st.ents.swap(tmp);
                st.snaps_this_sec.fetch_add(1, std::memory_order_relaxed);
            }
            continue;
        }
        if (kind == RWire::Kind::S2C_Pong) {
            if (blen >= 16) {
                uint64_t cts{}, sts{}; std::memcpy(&cts, body, 8); std::memcpy(&sts, body + 8, 8);
                double now_ms = (double)SDL_GetTicks64();
                st.rtt_ms.store(now_ms - (double)cts);
            }
            continue;
        }
    }
}

// ---------- SDL/bgfx boot helpers ----------
static void sdlFail(const char* msg) { spdlog::critical("{}: {}", msg, SDL_GetError()); std::exit(1); }

static bgfx::RendererType::Enum parseRenderer(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--renderer=", 11) == 0) {
            const char* v = argv[i] + 11;
            if (!std::strcmp(v, "d3d11")) return bgfx::RendererType::Direct3D11;
            if (!std::strcmp(v, "d3d12")) return bgfx::RendererType::Direct3D12;
            if (!std::strcmp(v, "gl"))    return bgfx::RendererType::OpenGL;
            if (!std::strcmp(v, "vk"))    return bgfx::RendererType::Vulkan;
            if (!std::strcmp(v, "noop"))  return bgfx::RendererType::Noop;
        }
    }
    return bgfx::RendererType::Count;
}

int main(int argc, char** argv) {
    // --- parse optional host/port
    RiftNet::Logging::Logger::Init();
    const char* host = "127.0.0.1"; uint16_t port = 8888;
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (std::strncmp(argv[i], "--port=", 7) == 0) port = (uint16_t)std::atoi(argv[i] + 7);
    }

    // --- Bring up RiftNet
    TimerResolutionScope _hires(1);
    NetState net;
    RiftClientConfig cfg{}; cfg.event_callback = &OnClientEvent; cfg.user_data = &net;
    net.h = rift_client_create(&cfg);
    if (!net.h) { spdlog::critical("rift_client_create failed"); return 10; }
    if (rift_client_connect(net.h, host, port) != RIFT_SUCCESS) {
        spdlog::critical("connect failed to {}:{}", host, port); return 11;
    }
    // wait for connected (short window)
    for (int i = 0; i < 200 && !net.connected.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!net.connected.load()) spdlog::warn("Not connected yet; continuing…");
    SendJoinOnce(net, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "brinn");

    // ---------- SDL window ----------
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) sdlFail("SDL_Init failed");
    int width = 1600, height = 900;
    SDL_Window* win = SDL_CreateWindow("RiftForgedClient3D",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) sdlFail("SDL_CreateWindow failed");

    int drawW = width, drawH = height;
    SDL_GetWindowSize(win, &drawW, &drawH);

    SDL_SysWMinfo wmi; SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) sdlFail("SDL_GetWindowWMInfo failed");

    bgfx::PlatformData pd{}; pd.nwh = wmi.info.win.window;
    bgfx::Init init{}; init.type = parseRenderer(argc, argv); init.platformData = pd;
    init.resolution.width = (uint32_t)drawW; init.resolution.height = (uint32_t)drawH;
    init.resolution.reset = BGFX_RESET_VSYNC;

    auto tryInit = [&](bgfx::RendererType::Enum r)->bool { bgfx::Init i = init; i.type = r; return bgfx::init(i); };
#if _WIN32
    if (!(init.type != bgfx::RendererType::Count ? tryInit(init.type)
        : tryInit(bgfx::RendererType::Direct3D11) || tryInit(bgfx::RendererType::OpenGL)
        || tryInit(bgfx::RendererType::Direct3D12) || tryInit(bgfx::RendererType::Vulkan))) {
        spdlog::critical("bgfx init failed"); return 12;
    }
#else
    if (!(init.type != bgfx::RendererType::Count ? tryInit(init.type)
        : tryInit(bgfx::RendererType::Vulkan) || tryInit(bgfx::RendererType::OpenGL))) {
        spdlog::critical("bgfx init failed"); return 12;
    }
#endif

    bgfx::setViewClear(0, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x303030ff, 1.0f, 0);
    bgfx::setViewRect(0, 0, 0, (uint16_t)init.resolution.width, (uint16_t)init.resolution.height);
    bgfx::setDebug(BGFX_DEBUG_TEXT);

    bool running = true, rotating = false;
    float yaw = 0.0f, pitch = -0.35f, dist = 6.0f;
    bool keyW = false, keyA = false, keyS = false, keyD = false, keyQ = false, keyE = false;

    auto last = std::chrono::high_resolution_clock::now();
    auto lastPing = std::chrono::steady_clock::now();
    SDL_SetRelativeMouseMode(SDL_FALSE);

    while (running) {
        SDL_Event e{};
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = false; break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    SDL_GetWindowSize(win, &drawW, &drawH);
                    if (drawW > 0 && drawH > 0) {
                        bgfx::reset((uint32_t)drawW, (uint32_t)drawH, init.resolution.reset);
                        bgfx::setViewRect(0, 0, 0, (uint16_t)drawW, (uint16_t)drawH);
                    }
                } break;
            case SDL_MOUSEWHEEL:
                dist -= (float)e.wheel.y * 0.5f; dist = bx::clamp(dist, 1.5f, 50.0f); break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_RIGHT) { rotating = true; SDL_SetRelativeMouseMode(SDL_TRUE); } break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_RIGHT) { rotating = false; SDL_SetRelativeMouseMode(SDL_FALSE); } break;
            case SDL_MOUSEMOTION:
                if (rotating) { yaw += (float)e.motion.xrel * 0.005f; pitch += (float)e.motion.yrel * 0.005f; pitch = bx::clamp(pitch, -1.3f, 1.3f); }
                break;
            case SDL_KEYDOWN: case SDL_KEYUP: {
                bool down = (e.type == SDL_KEYDOWN);
                switch (e.key.keysym.sym) {
                case SDLK_w: keyW = down; break; case SDLK_a: keyA = down; break;
                case SDLK_s: keyS = down; break; case SDLK_d: keyD = down; break;
                case SDLK_q: keyQ = down; break; case SDLK_e: keyE = down; break;
                case SDLK_ESCAPE: if (down) running = false; break;
                }
            } break;
            default: break;
            }
        }

        // --- networking
        NetDrainAndDecode(net);

        auto now = std::chrono::steady_clock::now();
        if (now - lastPing > std::chrono::seconds(2)) { SendPing(net); lastPing = now; }

        auto clamp1 = [](float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); };
        float strafe = 0, forward = 0, yawDir = 0;
        if (keyW) forward += 1; if (keyS) forward -= 1; if (keyD) strafe -= 1; if (keyA) strafe += 1;
        if (keyQ) yawDir += 1; if (keyE) yawDir -= 1;
        strafe = clamp1(strafe); forward = clamp1(forward); yawDir = clamp1(yawDir);
        if ((strafe || forward || yawDir) && net.sendLimiter.consume()) SendMovement(net, strafe, forward, yawDir);

        // --- camera
        auto tnow = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(tnow - last).count(); last = tnow;

        const float cy = std::cosf(pitch), sy = std::sinf(pitch);
        const float cx = std::cosf(yaw), sx = std::sinf(yaw);
        bx::Vec3 eye{ dist * cy * sx, dist * sy, dist * cy * cx };
        bx::Vec3 at{ 0.0f,0.0f,0.0f };
        bx::Vec3 up{ 0.0f,1.0f,0.0f };
        float view[16]; bx::mtxLookAt(view, eye, at, up);
        float proj[16]; bx::mtxProj(proj, 60.0f, float(drawW) / float(drawH),
            0.1f, 1000.0f, bgfx::getCaps()->homogeneousDepth);
        bgfx::setViewTransform(0, view, proj);
        bgfx::touch(0);

        // --- HUD (stats)
        bgfx::dbgTextClear();
        const bgfx::Caps* caps = bgfx::getCaps();
        bgfx::dbgTextPrintf(0, 0, 0x0f, "RiftForgedClient3D  host=%s:%u", host, (unsigned)port);
        bgfx::dbgTextPrintf(0, 1, 0x0e, "Renderer: %s", caps ? bgfx::getRendererName(caps->rendererType) : "unknown");
        bgfx::dbgTextPrintf(0, 2, 0x0a, "dt=%.2fms  rtt=%.1fms  snaps/s=%u  ents=%u  myId=%u",
            dt * 1000.0f, net.rtt_ms.load(), net.snaps_last_sec,
            (unsigned)net.ents.size(), (unsigned)net.my_id.load());

        bgfx::frame();
        SDL_Delay(1);
    }

    // teardown
    bgfx::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    rift_client_disconnect(net.h); rift_client_destroy(net.h);
    return 0;
}
