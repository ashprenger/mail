// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Synchronous wrapper around the asynchronous SMTP Domain API.
// Namespaces: smtp::async_domain (callbacks) and smtp::sync_domain (blocking calls).
//

#ifndef ASHPRENGER_MAIL_SMTP_SYNC_DOMAIN_H
#define ASHPRENGER_MAIL_SMTP_SYNC_DOMAIN_H

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <ashprenger/mail/smtp/domain.h>
#include <ashprenger/mail/smtp/object_send_result.h>

namespace ashprenger::mail::detail { class async_runner; }

namespace ashprenger::mail::smtp::sync_domain {

    using connection_options = async_domain::connection_options;
    using account = async_domain::account;
    using server_info = smtp::server_info;
    using send_result = smtp::send_result;

    // Blocking SMTP session: connect()/send()/quit() wait for the server and throw std::system_error.
    // Concurrent calls are serialized by an internal mutex.
    class connection {
        std::shared_ptr<::ashprenger::mail::detail::async_runner> runner_;
        std::shared_ptr<smtp::connection> inner_;
        mutable std::mutex mutex_;

        void ensure_caller_thread() const;

    public:
        connection(const std::string& host, std::optional<uint16_t> port = std::nullopt,
            const connection_options& options = {});
        ~connection();
        connection(const connection&) = delete;
        connection& operator=(const connection&) = delete;

        // Connects, sends EHLO, upgrades with STARTTLS if configured, authenticates with the strongest offered
        // password mechanism (or OAuth 2.0 in connect_oauth); empty user skips authentication.
        void connect(const std::string& user = {}, const std::string& secret = {}, const std::string& client_name = {});
        void connect_oauth(const std::string& user, const std::string& token, const std::string& client_name = {});
        // Sends the message and returns the server result; throws on failure.
        std::shared_ptr<send_result> send(const ::ashprenger::mail::message& mail);
        // Sends QUIT and waits for the server's reply.
        void quit();
        [[nodiscard]] std::shared_ptr<server_info> info() const;

        // Access to the underlying asynchronous connection (Advanced API).
        [[nodiscard]] const std::shared_ptr<smtp::connection>& native() const { return inner_; }
    };

    // Blocking outbox: each send() waits for the queue result (including retries).
    class outbox {
        std::shared_ptr<::ashprenger::mail::detail::async_runner> runner_;
        std::shared_ptr<smtp::outbox> inner_;
        mutable std::mutex mutex_;

        void ensure_caller_thread() const;

    public:
        explicit outbox(const account& where, unsigned connections = 1, const retry_policy& retry = {});
        ~outbox();
        outbox(const outbox&) = delete;
        outbox& operator=(const outbox&) = delete;

        // Blocks until the queue returns a send_result (including retries); throws on failure.
        std::shared_ptr<send_result> send(const ::ashprenger::mail::message& mail);
        // Number of messages waiting or being sent.
        [[nodiscard]] std::size_t pending() const;
        // Stops accepting new messages and closes the queue connections.
        void close();

        // Access to the underlying asynchronous outbox (Advanced API).
        [[nodiscard]] const std::shared_ptr<smtp::outbox>& native() const { return inner_; }
    };
}

#endif //ASHPRENGER_MAIL_SMTP_SYNC_DOMAIN_H
