// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Internal helper of the synchronous Domain wrappers: an io_context with a work guard and one worker thread.
// The worker owns a shared_ptr to the state, so a detach on the worker thread is safe.
//

#ifndef ASHPRENGER_MAIL_CORE_ASYNC_RUNNER_H
#define ASHPRENGER_MAIL_CORE_ASYNC_RUNNER_H

#include <exception>
#include <future>
#include <memory>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

namespace ashprenger::mail::detail {
    class async_runner {
        struct state {
            boost::asio::io_context io;
            boost::asio::executor_work_guard<boost::asio::io_context::executor_type> work;
            bool stopping {false};

            state() : work(boost::asio::make_work_guard(io)) {}
        };

        std::shared_ptr<state> state_;
        std::thread worker_;

    public:
        async_runner() : state_(std::make_shared<state>()) {}
        ~async_runner() { stop(); }
        async_runner(const async_runner&) = delete;
        async_runner& operator=(const async_runner&) = delete;
        async_runner(async_runner&&) = delete;
        async_runner& operator=(async_runner&&) = delete;

        boost::asio::io_context& io() { return state_->io; }

        void start() {
            if (worker_.joinable()) return;
            auto state = state_;
            worker_ = std::thread([state] { state->io.run(); });
        }

        [[nodiscard]] bool on_worker_thread() const noexcept {
            return worker_.joinable() && worker_.get_id() == std::this_thread::get_id();
        }

        // Executes the function serialized on the io_context thread and waits for its end. When it is called from
        // the worker thread itself, the function runs directly.
        template <typename Function>
        void run_sync(Function&& function) {
            if (!state_ || state_->stopping) {
                throw std::system_error(std::make_error_code(std::errc::operation_not_permitted),
                    "The asynchronous worker is stopped.");
            }
            if (on_worker_thread()) {
                function();
                return;
            }
            auto state = state_;
            auto promise = std::make_shared<std::promise<void>>();
            auto future = promise->get_future();
            boost::asio::post(state->io, [state, promise, function = std::forward<Function>(function)]() mutable {
                try {
                    function();
                    promise->set_value();
                } catch (...) {
                    promise->set_exception(std::current_exception());
                }
            });
            future.get();
        }

        void stop() noexcept {
            if (!state_) return;
            state_->stopping = true;
            const bool self = on_worker_thread();
            state_->work.reset();
            state_->io.stop();
            if (worker_.joinable()) {
                if (self) worker_.detach();
                else worker_.join();
            }
        }
    };
}

#endif //ASHPRENGER_MAIL_CORE_ASYNC_RUNNER_H
