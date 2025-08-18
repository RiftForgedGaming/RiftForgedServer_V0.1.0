// BenchClient.cpp — RiftNet latency microbench with in-client percentiles
#include "../include/RiftNet/RiftClient.hpp"
#include "../utilities/logger/Logger.hpp"
#include "../utilities/TimerResolution/TimerResolution.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono;
using RiftNet::Logging::Logger;

struct ClientState {
    RiftClientHandle handle = nullptr;
    std::chrono::steady_clock::time_point last_ping_sent_time{};
    bool connected = false;
    std::vector<double> rtt_us; // microseconds
};

static double percentile_from_sorted(const std::vector<double>& v, double p01) {
    if (v.empty()) return 0.0;
    if (p01 <= 0.0) return v.front();
    if (p01 >= 1.0) return v.back();
    const double idx = p01 * (v.size() - 1);
    const size_t i = static_cast<size_t>(idx);
    const double frac = idx - i;
    if (i + 1 >= v.size()) return v[i];
    return v[i] + (v[i + 1] - v[i]) * frac; // linear interp
}

// (Optional) trimmed mean that ignores the slowest tail (e.g., 1%)
static double trimmed_mean_us(std::vector<double> v, double tail01) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t cut = static_cast<size_t>(v.size() * (1.0 - tail01));
    if (cut == 0) cut = v.size();
    double s = std::accumulate(v.begin(), v.begin() + cut, 0.0);
    return s / static_cast<double>(cut);
}

static void print_histogram_ms(const std::vector<double>& v_sorted) {
    // bucket edges (ms)
    static const double edges[] = { 0.1,0.2,0.5,1,2,5,10,20,50,100,200,500,1000 };
    const size_t B = sizeof(edges) / sizeof(edges[0]);
    std::vector<size_t> bins(B + 1, 0); // last bin is > last edge

    for (double us : v_sorted) {
        double ms = us / 1000.0;
        size_t b = 0;
        while (b < B && ms > edges[b]) ++b;
        ++bins[b];
    }

    std::cout << "Histogram (ms):\n";
    size_t cum = 0;
    for (size_t b = 0; b < B; ++b) {
        size_t cnt = bins[b];
        cum += cnt;
        std::cout << "  <= " << std::setw(6) << edges[b] << " ms : "
            << std::setw(5) << cnt << " (" << std::fixed << std::setprecision(1)
            << (100.0 * double(cum) / v_sorted.size()) << "%)\n";
    }
    std::cout << "  >  " << std::setw(6) << edges[B - 1] << " ms : "
        << std::setw(5) << bins[B] << " (100.0%)\n";
}

// Event callback
static void ClientEventCallback(const RiftEvent* event, void* user) {
    auto* st = static_cast<ClientState*>(user);
    switch (event->type) {
    case RIFT_EVENT_CLIENT_CONNECTED:
        RF_NETWORK_INFO("Client: connected.");
        st->connected = true;
        break;
    case RIFT_EVENT_CLIENT_DISCONNECTED:
        RF_NETWORK_INFO("Client: disconnected.");
        st->connected = false;
        break;
    case RIFT_EVENT_PACKET_RECEIVED: {
        auto now = std::chrono::steady_clock::now();
        auto rtt = std::chrono::duration_cast<std::chrono::microseconds>(now - st->last_ping_sent_time).count();
        st->rtt_us.push_back(static_cast<double>(rtt));
        break;
    }
    default: break;
    }
}

int main(int argc, char** argv) {
    // High-res timer while we sleep(10 ms) between pings
    TimerResolutionScope _hires(15);

    Logger::Init();
    RF_NETWORK_INFO("--- RiftNet Latency Benchmark Client ---");

    // Config knobs (you can tweak here or add simple CLI parsing)
    const int total_pings = 1000;   // how many pings to send
    const int ping_interval_ms = 10;     // base interval between pings
    const int warmup_pings = 10;     // discard these first samples from reporting
    const bool jitter_interval = true;   // add small random jitter to avoid timer phase lock
    const int  jitter_ms = 3;      // +/- jitter range

    const char* out_csv = (argc >= 2 ? argv[1] : "latency_results.csv");

    ClientState state{};
    RiftClientConfig cfg{};
    cfg.event_callback = ClientEventCallback;
    cfg.user_data = &state;

    state.handle = rift_client_create(&cfg);
    if (!state.handle) {
        RF_NETWORK_CRITICAL("Failed to create RiftNet client.");
        return 1;
    }

    if (rift_client_connect(state.handle, "127.0.0.1", 8888) != RIFT_SUCCESS) {
        RF_NETWORK_CRITICAL("Connect failed.");
        rift_client_destroy(state.handle);
        return 2;
    }

    RF_NETWORK_INFO("Connecting…");
    while (!state.connected) std::this_thread::sleep_for(std::chrono::milliseconds(1));

    RF_NETWORK_INFO("Connected. Starting ping loop ({} pings @ ~{} ms).", total_pings, ping_interval_ms);
    state.rtt_us.reserve(total_pings);

    std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<int> jdist(-jitter_ms, jitter_ms);

    // Ping loop
    for (int i = 0; i < total_pings; ++i) {
        if (!state.connected) break;

        uint8_t payload[8] = { 0 }; // content doesn’t matter for echo
        state.last_ping_sent_time = std::chrono::steady_clock::now();
        rift_client_send(state.handle, payload, sizeof(payload));

        int sleep_ms = ping_interval_ms + (jitter_interval ? jdist(rng) : 0);
        if (sleep_ms < 0) sleep_ms = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
    }

    // Wait a moment for any stragglers
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    RF_NETWORK_INFO("Stopping client…");
    rift_client_disconnect(state.handle);
    rift_client_destroy(state.handle);

    if (state.rtt_us.empty()) {
        RF_NETWORK_ERROR("No RTT samples collected.");
        return 3;
    }

    // Write CSV
    {
        std::ofstream csv(out_csv);
        if (!csv) {
            RF_NETWORK_ERROR("Failed to open {} for writing.", out_csv);
        }
        else {
            csv << "PingNumber,RTT_us\n";
            for (size_t i = 0; i < state.rtt_us.size(); ++i) {
                csv << (i + 1) << "," << std::llround(state.rtt_us[i]) << "\n";
            }
            csv.close();
            RF_NETWORK_INFO("Saved {} samples to {}", state.rtt_us.size(), out_csv);
        }
    }

    // Stats (raw)
    std::vector<double> r = state.rtt_us;
    std::sort(r.begin(), r.end());

    // Drop warmup if requested (safe-guard bounds)
    std::vector<double> rr;
    if (r.size() > static_cast<size_t>(warmup_pings)) {
        rr.assign(r.begin() + warmup_pings, r.end());
    }
    else {
        rr = r;
    }

    // Pretty print
    auto print_block = [](const char* label, const std::vector<double>& s) {
        const size_t n = s.size();
        const double mean_us = n ? (std::accumulate(s.begin(), s.end(), 0.0) / double(n)) : 0.0;
        const double p50 = percentile_from_sorted(s, 0.50);
        const double p90 = percentile_from_sorted(s, 0.90);
        const double p95 = percentile_from_sorted(s, 0.95);
        const double p99 = percentile_from_sorted(s, 0.99);

        // tail counters
        auto count_gt = [&](double ms) { return std::count_if(s.begin(), s.end(), [&](double us) { return us > ms * 1000.0; }); };
        const size_t gt1 = count_gt(1.0);
        const size_t gt10 = count_gt(10.0);
        const size_t gt100 = count_gt(100.0);

        std::cout << "\n[" << label << "]\n";
        std::cout << "count: " << n << "\n";
        std::cout << std::fixed << std::setprecision(3);
        std::cout << "mean:  " << (mean_us / 1000.0) << " ms\n";
        std::cout << "P50:   " << (p50 / 1000.0) << " ms\n";
        std::cout << "P90:   " << (p90 / 1000.0) << " ms\n";
        std::cout << "P95:   " << (p95 / 1000.0) << " ms\n";
        std::cout << "P99:   " << (p99 / 1000.0) << " ms\n";
        std::cout << ">1ms:  " << gt1
            << "  |  >10ms: " << gt10
            << "  |  >100ms: " << gt100 << "\n";
        print_histogram_ms(s);
        };

    print_block("RAW (includes warmup + outliers)", r);
    print_block("TRIMMED (drops first warmup samples)", rr);

    // Optional: a trimmed mean that ignores the slowest 1% to show “typical” experience
    const double tmean1 = trimmed_mean_us(rr, 0.01);
    std::cout << "\ntrimmed_mean_99%: " << std::fixed << std::setprecision(3)
        << (tmean1 / 1000.0) << " ms\n";

    std::cout.flush();
    return 0;
}
