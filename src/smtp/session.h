// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the connection to the server.
//

#ifndef ASHPRENGER_MAIL_SMTP_SESSION_H
#define ASHPRENGER_MAIL_SMTP_SESSION_H

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <boost/asio.hpp>
#include <ashprenger/streams.hpp>
#include <ashprenger/containers/timed.hpp>
#include <ashprenger/mail/smtp/callbacks.h>
#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/mail/smtp/core.h>
#include <ashprenger/mail/smtp/errors.h>
#include "reply.h"
#include <ashprenger/mail/smtp/object_server_info.h>

namespace ashprenger::mail::smtp {
    class command;
}

namespace ashprenger::mail::smtp::detail {
    namespace asio = boost::asio;

    // How long the client waits for the reply of the server to one command
    constexpr std::chrono::seconds default_reply_timeout(30);
    // After the end of the data the server checks the message: RFC 5321 (4.5.3.2.6) advises 10 minutes
    constexpr std::chrono::minutes default_data_timeout(10);
    // The limits of a reply of the server: longer lines or more lines end the connection
    constexpr std::size_t max_reply_line = 64 * 1024;
    constexpr std::size_t max_reply_lines = 1000;

    // One connection to a server. SMTP is a dialogue: the client sends a command and waits for the reply. The
    // connection does the commands of the user one after another, in the order they were given; a command that is
    // made of several steps (sending of a message) is never mixed with another one.
    // The user has it through smtp::connection.
    // Threads: everything the session does runs on the strand of its stream (the callbacks of the stream, the timers,
    // the tasks), so the io_context may be run by several threads.
    struct send_job;

    class session : public std::enable_shared_from_this<session> {
        friend class smtp::command;
        friend struct access;
        friend struct send_job;

        struct pending;
        using task_t = std::function<void(const std::function<void()>& done)>;
        using reply_cb_t = std::function<void(const error_code&, const reply&)>;

        asio::io_context& io_context_;
        std::shared_ptr<streams::tcp_stream> stream_;
        std::string host_;
        uint16_t port_;
        streams::proxy_options proxy_;
        smtp::security security_;
        bool debug_ {false};
        std::atomic<bool> insecure_auth_allowed_ {false};    // the user has allowed the password to go in the open
        std::chrono::steady_clock::duration reply_timeout_ {default_reply_timeout};
        std::chrono::steady_clock::duration data_timeout_ {default_data_timeout};

        std::mutex mutex_;
        std::deque<task_t> tasks_;
        bool running_ {false};

        std::shared_ptr<server_info> info_;         // the answer to the last EHLO
        std::atomic<bool> greeted_ {false};
        std::atomic<bool> authenticated_ {false};
        std::atomic<bool> tls_ {false};

        session(asio::io_context& io_context, const std::string& host, uint16_t port, smtp::security security,
            bool verify_certificate, streams::proxy_options proxy);

        // A task is a command of the user. The tasks run one at a time: the task must call done() when it has finished.
        void enqueue(task_t task);
        void run_next();

        // Sends the text (nothing if it is empty) and reads one reply; without `read` only sends it (the reply is
        // empty then). The time-out is reply_timeout_ if it is not given. The text of a secret exchange is not
        // shown by debug().
        void exchange(const std::string& text, const reply_cb_t& callback, std::optional<std::chrono::steady_clock::duration> timeout = std::nullopt,
            bool secret = false, bool read = true);
        // The name of the client for EHLO when the user has not given one: the address of this side as a literal
        // ("[192.0.2.1]", RFC 5321 4.1.3); the servers refuse "localhost" more and more often
        [[nodiscard]] std::string default_client_name() const;
        void read_reply(const std::shared_ptr<pending>& request);
        void finish(const std::shared_ptr<pending>& request, const error_code& ec);
        void upgrade_tls(const std::function<void(const error_code&)>& callback);
        void log(std::string_view direction, std::string_view text, bool secret = false) const;

    public:
        // The port is 465 for security::tls, 587 for security::starttls and 25 for security::none if it is not given
        static std::shared_ptr<session> create(asio::io_context& io_context, const std::string& host,
            std::optional<uint16_t> port = std::nullopt, smtp::security security = smtp::security::tls,
            bool verify_certificate = true, const ashprenger::mail::proxy_options& proxy = {});
        virtual ~session();

        // Connects and waits for the greeting of the server (220)
        void async_connect(const status_lambda_t& callback);
        void disconnect();
        [[nodiscard]] bool connected() const;
        [[nodiscard]] bool authenticated() const;
        // The traffic is encrypted now
        [[nodiscard]] bool tls_active() const;
        [[nodiscard]] smtp::security security() const;
        // The answer of the server to the last EHLO; nullptr before it and after STARTTLS
        [[nodiscard]] std::shared_ptr<server_info> info() const;
        // How long the client waits for the reply to one command (30 seconds if it is not set); the connection is closed after a time-out
        void reply_timeout(std::chrono::steady_clock::duration timeout);
        // How long the client waits for the reply after the whole message has been sent (10 minutes if it is not set)
        void data_timeout(std::chrono::steady_clock::duration timeout);
        // Prints the dialogue to the standard output (passwords are hidden)
        void debug(bool on);
        // The user agrees to send the password over an unencrypted connection (security::none); authenticate() refuses
        // it without this flag
        void allow_insecure_auth(bool on);
        [[nodiscard]] bool allow_insecure_auth() const;
    };
}

#endif //ASHPRENGER_MAIL_SMTP_SESSION_H
