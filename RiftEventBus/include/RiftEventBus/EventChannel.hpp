// File: RiftEventBus/include/EventChannel.hpp

#pragma once

#include "EventHandle.hpp"
#include <unordered_map>
#include <vector>
#include <mutex>
#include <memory>
#include <string>
#include <typeindex>
#include <functional>
#include <algorithm>

namespace RFB {

    class EventChannel {
    public:
        template<typename EventT>
        using Handler = std::function<void(const EventT&)>;

        template<typename EventT>
        EventHandle Subscribe(const std::string& channel, Handler<EventT> handler) {
            std::lock_guard<std::mutex> lock(mutex_);
            auto& handlers = channels_[channel][typeid(EventT)];

            auto wrapped = std::make_shared<Handler<EventT>>(std::move(handler));
            handlers.push_back(wrapped);

            return EventHandle([wrapped, &handlers]() {
                auto it = std::find(handlers.begin(), handlers.end(), wrapped);
                if (it != handlers.end()) {
                    handlers.erase(it);
                }
                });
        }

        template<typename EventT>
        void Emit(const std::string& channel, const EventT& event) {
            std::lock_guard<std::mutex> lock(mutex_);
            auto chanIt = channels_.find(channel);
            if (chanIt == channels_.end()) return;

            auto eventIt = chanIt->second.find(typeid(EventT));
            if (eventIt == chanIt->second.end()) return;

            for (auto& fn : eventIt->second) {
                auto typed = std::static_pointer_cast<Handler<EventT>>(fn);
                if (typed) (*typed)(event);
            }
        }

        static EventChannel& Global() {
            static EventChannel instance;
            return instance;
        }

    private:
        using ErasedHandler = std::shared_ptr<void>;
        using HandlerList = std::vector<ErasedHandler>;
        using ChannelRegistry = std::unordered_map<std::type_index, HandlerList>;

        std::unordered_map<std::string, ChannelRegistry> channels_;
        std::mutex mutex_;
    };

}
