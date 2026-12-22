// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Internal helpers of the synchronous Domain wrappers: wait for a callback through std::promise/std::future.
//

#ifndef ASHPRENGER_MAIL_CORE_SYNC_CALL_H
#define ASHPRENGER_MAIL_CORE_SYNC_CALL_H

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include <ashprenger/mail/core/callbacks.h>
#include <ashprenger/mail/core/errors.h>

namespace ashprenger::mail::detail {
    [[noreturn]] inline void throw_sync_error(const error_code& ec, const std::string& message) {
        throw std::system_error(ec, message);
    }

    // Runs an asynchronous operation whose callback is status_lambda_t and waits for it.
    template <typename Start>
    void wait_status(Start&& start) {
        auto promise = std::make_shared<std::promise<void>>();
        auto future = promise->get_future();
        start(status_lambda_t([promise](const error_code& ec, const std::string& message) {
            try {
                if (ec) throw_sync_error(ec, message);
                promise->set_value();
            } catch (...) {
                promise->set_exception(std::current_exception());
            }
        }));
        future.get();
    }

    // Runs an asynchronous operation whose callback carries a value of type T and waits for it.
    template <typename T, typename Start>
    T wait_value(Start&& start) {
        auto promise = std::make_shared<std::promise<T>>();
        auto future = promise->get_future();
        start([promise](const error_code& ec, const std::string& message, const T& value) {
            try {
                if (ec) throw_sync_error(ec, message);
                promise->set_value(value);
            } catch (...) {
                promise->set_exception(std::current_exception());
            }
        });
        return future.get();
    }

    // Runs an asynchronous command that returns an object of type T (derived from Object) and waits for it.
    template <typename T, typename Object, typename Start>
    std::shared_ptr<T> wait_object(Start&& start) {
        auto promise = std::make_shared<std::promise<std::shared_ptr<T>>>();
        auto future = promise->get_future();
        const std::function<void(const error_code&, const std::string&, const std::shared_ptr<Object>&)> callback =
            [promise](const error_code& ec, const std::string& message, const std::shared_ptr<Object>& obj) {
                try {
                    if (ec) throw_sync_error(ec, message);
                    auto result = std::dynamic_pointer_cast<T>(obj);
                    if (!result) throw std::system_error(std::make_error_code(std::errc::protocol_error), "Unexpected object type.");
                    promise->set_value(std::move(result));
                } catch (...) {
                    promise->set_exception(std::current_exception());
                }
            };
        start(callback);
        return future.get();
    }
}

#endif //ASHPRENGER_MAIL_CORE_SYNC_CALL_H
