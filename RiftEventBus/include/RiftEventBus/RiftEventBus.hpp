#pragma once

#include "EventHandle.hpp"
#include "EventQueue.hpp"
#include "EventChannel.hpp"
#include "EventProfiler.hpp"
#include "EventStats.hpp"

#include <functional>
#include <unordered_map>
#include <typeindex>
#include <vector>
#include <memory>
#include <mutex>
#include <algorithm>

namespace RFB {

    class RiftEventBus {
    public:
        template<typename EventT>
        using Handler = std::function<void(const EventT&)>;

        template<typename EventT>
        static EventHandle Subscribe(Handler<EventT> handler) {
            auto& instance = Get();

            auto wrapped = std::make_shared<Handler<EventT>>(std::move(handler));
            const std::type_index key = typeid(EventT);

            {
                std::lock_guard<std::mutex> lock(instance.handlerMutex_);
                instance.handlers_[key].push_back(wrapped);
            }

            EventProfiler::CountSubscribed<EventT>();

            // Capture only stable values; never capture references into unordered_map storage.
            return EventHandle([key, weak = std::weak_ptr<void>(wrapped)]() {
                if (auto alive = weak.lock()) {
                    Get().unsubscribe_(key, alive);
                    EventProfiler::CountUnsubscribed<EventT>();
                }
                });
        }

        template<typename EventT>
        static void Emit(const EventT& event) {
            auto& instance = Get();
            EventProfiler::CountEmit<EventT>();

            const std::type_index key = typeid(EventT);

            // Copy handler list under lock, invoke out of lock to avoid deadlocks / long stalls.
            HandlerList snapshot;
            {
                std::lock_guard<std::mutex> lock(instance.handlerMutex_);
                auto it = instance.handlers_.find(key);
                if (it == instance.handlers_.end()) return;
                snapshot = it->second; // shared_ptr copy is cheap
            }

            for (auto& fn : snapshot) {
                auto typed = std::static_pointer_cast<Handler<EventT>>(fn);
                if (typed) (*typed)(event);
            }
        }

        template<typename EventT>
        static void Post(const EventT& event) {
            EventProfiler::CountQueued<EventT>();
            Get().eventQueue_.Post<EventT>(event, [](const EventT& e) { Emit(e); });
        }

        template<typename EventT>
        static void PostDelayed(const EventT& event, uint64_t delayMs) {
            EventProfiler::CountQueued<EventT>();
            Get().eventQueue_.PostDelayed<EventT>(event, delayMs, [](const EventT& e) { Emit(e); });
        }

        static void ProcessQueue() {
            Get().eventQueue_.Process();
        }

    private:
        RiftEventBus() = default;

        static RiftEventBus& Get() {
            static RiftEventBus instance;
            return instance;
        }

        using ErasedHandler = std::shared_ptr<void>;
        using HandlerList = std::vector<ErasedHandler>;

        void unsubscribe_(const std::type_index& key, const ErasedHandler& target) {
            std::lock_guard<std::mutex> lock(handlerMutex_);
            auto it = handlers_.find(key);
            if (it == handlers_.end()) return;

            auto& list = it->second;
            auto pos = std::find(list.begin(), list.end(), target);
            if (pos != list.end()) list.erase(pos);
        }

        std::unordered_map<std::type_index, HandlerList> handlers_;
        std::mutex handlerMutex_;
        EventQueue eventQueue_;
    };

} // namespace RFB
