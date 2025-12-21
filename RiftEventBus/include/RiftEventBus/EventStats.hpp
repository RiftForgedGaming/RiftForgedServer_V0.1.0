// File: RiftEventBus/include/EventStats.hpp

#pragma once

#include <unordered_map>
#include <typeindex>
#include <string>
#include <mutex>
#include <iostream>
#include <iomanip>

namespace RFB {

    class EventStats {
    public:
        struct ChannelData {
            size_t emits = 0;
            size_t queued = 0;
        };

        // Increment emit counter
        template<typename EventT>
        static void CountEmit(const std::string& channel) {
            std::lock_guard<std::mutex> lock(Get().mutex_);
            Get().stats_[channel][typeid(EventT)].emits++;
        }

        // Increment queued counter
        template<typename EventT>
        static void CountQueued(const std::string& channel) {
            std::lock_guard<std::mutex> lock(Get().mutex_);
            Get().stats_[channel][typeid(EventT)].queued++;
        }

        static void PrintReport() {
            std::lock_guard<std::mutex> lock(Get().mutex_);
            std::cout << "\n=== RiftEventStats Report ===\n";
            for (const auto& [channel, typeMap] : Get().stats_) {
                std::cout << "[Channel] " << channel << "\n";
                for (const auto& [type, data] : typeMap) {
                    std::cout << "  Type: " << std::setw(32) << type.name()
                        << " | Emits: " << std::setw(5) << data.emits
                        << " | Queued: " << std::setw(5) << data.queued
                        << "\n";
                }
            }
        }

    private:
        EventStats() = default;

        static EventStats& Get() {
            static EventStats instance;
            return instance;
        }

        std::unordered_map<std::string, std::unordered_map<std::type_index, ChannelData>> stats_;
        std::mutex mutex_;
    };

}
