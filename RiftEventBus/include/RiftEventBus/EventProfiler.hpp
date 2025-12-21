// File: RiftEventBus/include/EventProfiler

#pragma once

#include <unordered_map>
#include <typeindex>
#include <atomic>
#include <mutex>
#include <string>
#include <iostream>

namespace RFB {

    class EventProfiler {
    public:
        struct ProfileData {
            std::atomic<size_t> emits{ 0 };
            std::atomic<size_t> queued{ 0 };
            std::atomic<size_t> subscribers{ 0 };
        };

        template<typename EventT>
        static void CountEmit() {
            GetOrCreate<EventT>().emits++;
        }

        template<typename EventT>
        static void CountQueued() {
            GetOrCreate<EventT>().queued++;
        }

        template<typename EventT>
        static void CountSubscribed() {
            GetOrCreate<EventT>().subscribers++;
        }

        template<typename EventT>
        static void CountUnsubscribed() {
            GetOrCreate<EventT>().subscribers--;
        }

        static void PrintReport() {
            std::lock_guard<std::mutex> lock(Get().mutex_);
            std::cout << "\n=== RiftEventProfiler Report ===\n";
            for (const auto& [type, data] : Get().stats_) {
                std::cout << "Type: " << type.name()
                    << " | Emits: " << data.emits
                    << " | Queued: " << data.queued
                    << " | Subscribers: " << data.subscribers
                    << "\n";
            }
        }

    private:
        EventProfiler() = default;

        static EventProfiler& Get() {
            static EventProfiler instance;
            return instance;
        }

        template<typename EventT>
        static ProfileData& GetOrCreate() {
            std::lock_guard<std::mutex> lock(Get().mutex_);
            return Get().stats_[typeid(EventT)];
        }

        std::unordered_map<std::type_index, ProfileData> stats_;
        std::mutex mutex_;
    };

}
