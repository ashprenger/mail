// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Synchronous wrapper around the asynchronous SMTP Domain API.
//

#include <ashprenger/mail/smtp/sync_domain.h>

#include <future>
#include <system_error>
#include <thread>

#include "async_runner.h"
#include "sync_call.h"

namespace ashprenger::mail::smtp::sync_domain {
    namespace detail = ::ashprenger::mail::detail;
    void connection::ensure_caller_thread() const {
        if (runner_ && runner_->on_worker_thread())
            throw std::system_error(make_error_code(errc::invalid_argument),
                "A synchronous call cannot be made from the worker thread.");
    }

    void outbox::ensure_caller_thread() const {
        if (runner_ && runner_->on_worker_thread())
            throw std::system_error(make_error_code(errc::invalid_argument),
                "A synchronous call cannot be made from the worker thread.");
    }

    connection::connection(const std::string& host, const std::optional<uint16_t> port, const connection_options& options)
        : runner_(std::make_shared<::ashprenger::mail::detail::async_runner>()),
          inner_(async_domain::create_connection(runner_->io(), host, port, options)) {
        runner_->start();
    }

    connection::~connection() {
        if (inner_ && runner_) {
            try {
                runner_->run_sync([conn = inner_] { conn->disconnect(); });
            } catch (...) {}
        }
        if (runner_) runner_->stop();
    }

    void connection::connect(const std::string& user, const std::string& secret, const std::string& client_name) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::connect(inner_, user, secret, callback, client_name); });
    }

    void connection::connect_oauth(const std::string& user, const std::string& token, const std::string& client_name) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::connect_oauth(inner_, user, token, callback, client_name); });
    }

    // Blocking send: posts the asynchronous SMTP send and converts its result or error to a value/exception.
    std::shared_ptr<send_result> connection::send(const ::ashprenger::mail::message& mail) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<send_result, smtp::object>([&](const auto& callback) { async_domain::send(inner_, mail, callback); });
    }

    void connection::quit() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::quit(inner_, callback); });
    }

    std::shared_ptr<server_info> connection::info() const {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return inner_ ? inner_->info() : nullptr;
    }

    outbox::outbox(const account& where, const unsigned connections, const retry_policy& retry)
        : runner_(std::make_shared<::ashprenger::mail::detail::async_runner>()),
          inner_(async_domain::create_outbox(runner_->io(), where, connections, retry)) {
        runner_->start();
    }

    outbox::~outbox() {
        if (inner_ && runner_) {
            try {
                runner_->run_sync([box = inner_] { box->close(); });
            } catch (...) {}
        }
        if (runner_) runner_->stop();
    }

    // Blocking outbox send: waits for the queue result including its retry policy.
    std::shared_ptr<send_result> outbox::send(const ::ashprenger::mail::message& mail) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<send_result, smtp::object>([&](const auto& callback) { inner_->send(mail, callback); });
    }

    std::size_t outbox::pending() const {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return inner_ ? inner_->pending() : 0;
    }

    void outbox::close() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        if (inner_ && runner_) {
            try {
                runner_->run_sync([box = inner_] { box->close(); });
            } catch (...) {}
        }
    }
}
