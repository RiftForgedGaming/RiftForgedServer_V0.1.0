// =========================== RiftEventBus.cpp ===========================
#include "pch.h"
#include "../../include/RiftEventBus/RiftEventBus.hpp"
#include <algorithm>
#include <mutex>
#include <new>
#include <cstring>

namespace RFB {

    static HandlerReg g_handlers[(int)Stage::COUNT][1024]; // up to 1024 event types per stage (tweak as needed)
    static std::mutex g_pub_mutex;

    void EventBus::init(const BusConfig& cfg) {
        cfg_ = cfg;
        for (int s = 0; s < (int)Stage::COUNT; ++s) central_[s].clear();
    }

    void EventBus::register_handler(Stage s, uint16_t type, HandlerFn fn, void* user) {
        g_handlers[(int)s][type] = { fn, user };
    }

    void EventBus::begin_tick(uint64_t tick) {
        current_tick_ = tick;
        for (int s = 0; s < (int)Stage::COUNT; ++s) central_[s].clear();
    }

    EventBus::TLSQueues* EventBus::get_tls(uint16_t producer) {
        thread_local TLSQueues* tls = nullptr;
        if (!tls) {
            tls = new TLSQueues();
            tls->producer = producer;
            // pre-reserve to avoid churn; tune as you like
            for (auto& v : tls->q) v.reserve(4096);
            std::lock_guard<std::mutex> lock(g_pub_mutex);
            publishers_.push_back(tls);
        }
        return tls;
    }

    void EventBus::add_publisher(TLSQueues* p) {
        std::lock_guard<std::mutex> lock(g_pub_mutex);
        publishers_.push_back(p);
    }

    bool EventBus::publish(Stage s, uint16_t type, uint16_t priority, uint16_t producer, const void* payload, size_t bytes) {
        if (!payload && bytes > 0) return false;
        TLSQueues* tls = get_tls(producer);

        // soft cap enforcement: let TLS accept, we'll drop at merge if over cap
        Rec r; r.h.tick = current_tick_; r.h.stage = s; r.h.priority = priority; r.h.producer = producer; r.h.seq = ++tls->seq; r.h.type = type;
        r.bytes.resize(bytes);
        if (bytes) std::memcpy(r.bytes.data(), payload, bytes);
        tls->q[(int)s].push_back(std::move(r));
        return true;
    }

    void EventBus::end_stage(Stage s) {
        // Merge all TLS queues → central_[s]
        std::vector<Rec>& dst = central_[(int)s];
        // gather and total size
        size_t total = 0;
        {
            std::lock_guard<std::mutex> lock(g_pub_mutex);
            for (TLSQueues* p : publishers_) total += p->q[(int)s].size();
            dst.clear(); dst.reserve(total);
            for (TLSQueues* p : publishers_) {
                auto& src = p->q[(int)s];
                for (auto& r : src) dst.push_back(std::move(r));
                src.clear();
            }
        }
        // Deterministic order: (priority asc, producer asc, seq asc)
        std::stable_sort(dst.begin(), dst.end(), [](const Rec& a, const Rec& b) {
            if (a.h.priority != b.h.priority) return a.h.priority < b.h.priority;
            if (a.h.producer != b.h.producer) return a.h.producer < b.h.producer;
            return a.h.seq < b.h.seq;
            });

        // Enforce cap: drop lowest priority tail
        if (dst.size() > cfg_.max_events_per_tick) {
            // find cutoff by priority
            const uint16_t worst_pri = dst.back().h.priority;
            // erase from the last event whose priority == worst_pri backwards to cap
            size_t keep = cfg_.max_events_per_tick;
            // We drop from the end (highest priority value)
            if (keep < dst.size()) dst.resize(keep);
            // NOTE: If you want nuanced drop (only FX), implement a type mask here.
        }
    }

    void EventBus::dispatch_stage(Stage s) {
        auto& dq = central_[(int)s];
        for (const Rec& r : dq) {
            HandlerReg hr = g_handlers[(int)s][r.h.type];
            if (hr.fn) {
                hr.fn(r.h, r.bytes.data(), r.bytes.size(), hr.user);
            }
        }
        dq.clear();
    }

    void EventBus::clear_tick() {
        for (int s = 0; s < (int)Stage::COUNT; ++s) central_[s].clear();
    }

    size_t EventBus::central_size(Stage s) const { return central_[(int)s].size(); }

} // namespace RFB


