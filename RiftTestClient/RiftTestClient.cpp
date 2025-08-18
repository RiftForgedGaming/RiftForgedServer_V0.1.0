// RiftTestClient.cpp — minimal 2D test client (WASD moves entity #0)
#define NOMINMAX
#define SDL_MAIN_HANDLED

#include <algorithm>

#include "../RiftNet/include/RiftNet/RiftClient.hpp"
#include "../RiftNet/utilities/Logger/Logger.hpp"
#include "../RiftNet/utilities/TimerResolution/TimerResolution.hpp"

// RFH wire decode (your single-header)
#include "../RiftSyncServer/include/RFH_Wire_Decode/rfh_wire_decode.hpp"

#include <SDL2/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────
// Protocol: must match the server
static constexpr uint16_t EVT_INPUT = 1;
struct EvInput { uint32_t id; float mx, my; float ax, ay; uint32_t buttons; };

// ─────────────────────────────────────────────────────────────
// Small token bucket to avoid flooding the server with inputs
struct TokenBucket {
    double rate_per_s{ 60.0 };   // tokens added per second
    double burst{ 8.0 };         // max tokens
    double tokens{ 8.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();

    bool consume(double n = 1.0) {
        using clock = std::chrono::steady_clock;
        auto now = clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        tokens = (std::min)(burst, tokens + dt * rate_per_s); // NOMINMAX-safe
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

// ─────────────────────────────────────────────────────────────
struct ClientState {
    RiftClientHandle handle = nullptr;
    std::atomic<bool> connected{ false };

    // inbound frames (raw) → decoded on main thread
    std::mutex inbox_mtx;
    std::vector<std::vector<uint8_t>> inbox;

    // local mirror of server state for rendering
    RFHClientMirror mirror;

    // input & timing
    TokenBucket input_limiter;     // 60 pps, burst 8
    float move_speed = 3.0f;       // units/sec on server
    uint32_t my_entity_id = 0;     // demo: steer entity #0
};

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

// Decode all pending frames into the mirror
static void DrainAndDecode(ClientState& st) {
    std::vector<std::vector<uint8_t>> local;
    {
        std::lock_guard<std::mutex> lk(st.inbox_mtx);
        local.swap(st.inbox);
    }
    for (auto& frame : local) {
        uint64_t tick = 0;
        if (!RFH_apply_frame(st.mirror, frame.data(), frame.size(), tick)) {
            RF_NETWORK_WARN("RFH_apply_frame failed (len={})", (uint32_t)frame.size());
        }
    }
}

// Render: simple top-down view (px,py) → pixels
static void Render(SDL_Renderer* R, const RFHClientMirror& mirror, int W, int H, float pixels_per_unit) {
    SDL_SetRenderDrawColor(R, 10, 12, 14, 255);
    SDL_RenderClear(R);

    // axes
    SDL_SetRenderDrawColor(R, 40, 40, 40, 255);
    int cx = W / 2, cy = H / 2;
    SDL_RenderDrawLine(R, 0, cy, W, cy);
    SDL_RenderDrawLine(R, cx, 0, cx, H);

    // entities as small squares
    SDL_SetRenderDrawColor(R, 180, 220, 255, 255);
    mirror.enumerate([&](uint32_t /*id*/, const RFH_T& t, const RFH_A& /*a*/) -> bool {
        const int x = cx + int(t.px * pixels_per_unit);
        const int y = cy - int(t.py * pixels_per_unit);     
        SDL_Rect r{ x - 2, y - 2, 4, 4 };
        SDL_RenderFillRect(R, &r);
        return true;
        });

    SDL_RenderPresent(R);
}

// ─────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    RiftNet::Logging::Logger::Init();

    const char* host = (argc > 1) ? argv[1] : "127.0.0.1";
    const uint16_t port = 8888;

    ClientState st;
    st.input_limiter.rate_per_s = 60.0;
    st.input_limiter.burst = 8.0;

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

    // SDL2 bring-up
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        rift_client_destroy(st.handle);
        return 3;
    }

    const int W = 1024, H = 768;
    SDL_Window* win = SDL_CreateWindow("RiftTestClient — 2D",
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

    // Main loop @ ~60 FPS render; decode every frame; send inputs if any
    bool running = true;
    bool keyW = false, keyA = false, keyS = false, keyD = false;
    auto prev = std::chrono::steady_clock::now();
    const float pixels_per_unit = 50.0f;

    while (running) {
        // timing
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;

        // events
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
                bool down = (e.type == SDL_KEYDOWN);
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE: if (down) running = false; break;
                case SDLK_w: keyW = down; break;
                case SDLK_a: keyA = down; break;
                case SDLK_s: keyS = down; break;
                case SDLK_d: keyD = down; break;
                default: break;
                }
            }
        }

        // drain network → update mirror
        DrainAndDecode(st);

        // compose input delta
        float mx = 0.0f, my = 0.0f;
        if (keyW) my += st.move_speed * dt;
        if (keyS) my -= st.move_speed * dt;
        if (keyD) mx += st.move_speed * dt;
        if (keyA) mx -= st.move_speed * dt;

        if ((mx != 0.0f || my != 0.0f) && st.connected.load(std::memory_order_acquire)) {
            if (st.input_limiter.consume(1.0)) {
                EvInput in{ st.my_entity_id, mx, my, 0.0f, 0.0f, 0u };
                (void)rift_client_send(st.handle, reinterpret_cast<const uint8_t*>(&in), sizeof(in));
            }
        }

        // draw
        Render(rnd, st.mirror, W, H, pixels_per_unit);
    }

    // teardown
    SDL_DestroyRenderer(rnd);
    SDL_DestroyWindow(win);
    SDL_Quit();

    rift_client_disconnect(st.handle);
    rift_client_destroy(st.handle);
    std::cout << "Bye.\n";
    return 0;
}
