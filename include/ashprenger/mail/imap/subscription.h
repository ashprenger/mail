// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// RAII handle of a callback subscription: the destructor (or reset()) removes the callback.
//

#ifndef ASHPRENGER_MAIL_IMAP_SUBSCRIPTION_H
#define ASHPRENGER_MAIL_IMAP_SUBSCRIPTION_H

#include <functional>
#include <utility>

namespace ashprenger::mail::imap {

    class subscription {
        std::function<void()> cancel_;

    public:
        subscription() = default;
        explicit subscription(std::function<void()> cancel) : cancel_(std::move(cancel)) {}
        subscription(subscription&& other) noexcept : cancel_(std::exchange(other.cancel_, {})) {}
        subscription& operator=(subscription&& other) noexcept {
            if (this != &other) {
                reset();
                cancel_ = std::exchange(other.cancel_, {});
            }
            return *this;
        }
        subscription(const subscription&) = delete;
        subscription& operator=(const subscription&) = delete;
        ~subscription() { reset(); }

        // Removes the callback now; the later destruction does nothing
        void reset() noexcept {
            if (!cancel_) return;
            auto cancel = std::exchange(cancel_, {});
            cancel();
        }

        [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(cancel_); }
    };
}

#endif //ASHPRENGER_MAIL_IMAP_SUBSCRIPTION_H
