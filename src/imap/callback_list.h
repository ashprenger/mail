// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Thread-safe list of callbacks with RAII subscriptions (internal).
//

#ifndef ASHPRENGER_MAIL_IMAP_CALLBACK_LIST_H
#define ASHPRENGER_MAIL_IMAP_CALLBACK_LIST_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include <ashprenger/mail/imap/subscription.h>

namespace ashprenger::mail::imap::detail {

    // Several subscribers may listen to one event. The callbacks are called without the mutex; a callback may
    // add or remove subscriptions, including its own. Removing a subscription prevents the next calls; a call
    // that has already begun finishes (use weak_ptr inside the lambda if the owner may be destroyed).
    template <typename... Args>
    class callback_list : public std::enable_shared_from_this<callback_list<Args...>> {
        struct entry {
            uint64_t id;
            std::shared_ptr<std::atomic<bool>> active;
            std::function<void(Args...)> callback;
        };

        mutable std::mutex mutex_;
        uint64_t next_id_ {0};
        std::vector<std::shared_ptr<entry>> entries_;

    public:
        using callback_t = std::function<void(Args...)>;

        [[nodiscard]] subscription add(callback_t callback) {
            if (!callback) return {};
            auto active = std::make_shared<std::atomic<bool>>(true);
            uint64_t id = 0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                id = ++next_id_;
                entries_.push_back(std::make_shared<entry>(entry{id, active, std::move(callback)}));
            }
            const std::weak_ptr<callback_list> weak = this->weak_from_this();
            return subscription([weak, id, active]() {
                active->store(false, std::memory_order_release);
                if (const auto self = weak.lock()) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    std::erase_if(self->entries_, [id](const std::shared_ptr<entry>& item) { return item->id == id; });
                }
            });
        }

        // Adds a callback that lives until clear(); used by the old on_* setters
        void add_permanent(callback_t callback) {
            if (!callback) return;
            auto active = std::make_shared<std::atomic<bool>>(true);
            std::lock_guard<std::mutex> lock(mutex_);
            entries_.push_back(std::make_shared<entry>(entry{++next_id_, active, std::move(callback)}));
        }

        void clear() {
            std::vector<std::shared_ptr<entry>> old;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                old.swap(entries_);
            }
            for (const auto& item : old) item->active->store(false, std::memory_order_release);
        }

        void notify(Args... args) const {
            std::vector<std::shared_ptr<entry>> copy;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                copy = entries_;
            }
            for (const auto& item : copy) {
                if (item->active->load(std::memory_order_acquire) && item->callback)
                    item->callback(args...);
            }
        }
    };
}

#endif //ASHPRENGER_MAIL_IMAP_CALLBACK_LIST_H
