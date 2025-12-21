// File: RiftEventBus/include/EventQueue.hpp

#pragma once

#include <memory>
#include <mutex>
#include <queue>
#include <chrono>
#include <functional>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <vector>
#include <algorithm>

namespace RFB {

    class EventQueue {
    public:
        struct IQueuedEvent {
            virtual ~IQueuedEvent() = default;
            virtual void emit() = 0;
        };

        template<typename EventT>
        class QueuedEvent : public IQueuedEvent {
        public:
            QueuedEvent(const EventT& event, std::function<void(const EventT&)> dispatcher)
                : event_(event), dispatcher_(std::move(dispatcher)) {
            }

            void emit() override {
                dispatcher_(event_);
            }

        private:
            EventT event_;
            std::function<void(const EventT&)> dispatcher_;
        };

        EventQueue() {
            running_ = true;
            timerThread_ = std::thread([this]() { this->TimerLoop(); });
        }

        ~EventQueue() {
            running_ = false;
            cv_.notify_all();
            if (timerThread_.joinable()) timerThread_.join();
        }

        template<typename EventT>
        void Post(const EventT& event, std::function<void(const EventT&)> dispatcher) {
            std::lock_guard<std::mutex> lock(immediateMutex_);
            immediateQueue_.emplace(std::make_unique<QueuedEvent<EventT>>(event, std::move(dispatcher)));
        }

        template<typename EventT>
        void PostDelayed(const EventT& event, uint64_t delayMs, std::function<void(const EventT&)> dispatcher) {
            auto fireTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
            std::lock_guard<std::mutex> lock(delayedMutex_);
            delayedQueue_.emplace_back(fireTime, std::make_unique<QueuedEvent<EventT>>(event, std::move(dispatcher)));
            cv_.notify_all();
        }

        void Process() {
            std::queue<std::unique_ptr<IQueuedEvent>> localQueue;
            {
                std::lock_guard<std::mutex> lock(immediateMutex_);
                std::swap(localQueue, immediateQueue_);
            }

            while (!localQueue.empty()) {
                localQueue.front()->emit();
                localQueue.pop();
            }
        }

    private:
        using TimePoint = std::chrono::steady_clock::time_point;
        using TimedEvent = std::pair<TimePoint, std::unique_ptr<IQueuedEvent>>;

        struct Compare {
            bool operator()(const TimedEvent& a, const TimedEvent& b) const {
                return a.first > b.first; // for sorting
            }
        };

        void TimerLoop() {
            while (running_) {
                std::unique_lock<std::mutex> lock(delayedMutex_);
                if (delayedQueue_.empty()) {
                    cv_.wait(lock);
                    continue;
                }

                // Sort to get the earliest first
                std::sort(delayedQueue_.begin(), delayedQueue_.end(), Compare{});
                auto now = std::chrono::steady_clock::now();
                auto& next = delayedQueue_.front();

                if (now >= next.first) {
                    {
                        std::lock_guard<std::mutex> outLock(immediateMutex_);
                        immediateQueue_.push(std::move(next.second));
                    }
                    delayedQueue_.erase(delayedQueue_.begin());
                }
                else {
                    cv_.wait_until(lock, next.first);
                }
            }
        }

        std::queue<std::unique_ptr<IQueuedEvent>> immediateQueue_;
        std::mutex immediateMutex_;

        std::vector<TimedEvent> delayedQueue_;
        std::mutex delayedMutex_;
        std::condition_variable cv_;

        std::atomic<bool> running_;
        std::thread timerThread_;
    };

}
