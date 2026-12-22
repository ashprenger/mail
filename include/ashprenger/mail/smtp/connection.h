// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the connection to the server.
//

#ifndef ASHPRENGER_MAIL_SMTP_CONNECTION_H
#define ASHPRENGER_MAIL_SMTP_CONNECTION_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <boost/asio/io_context.hpp>

#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/mail/smtp/callbacks.h>
#include <ashprenger/mail/smtp/core.h>

namespace ashprenger::mail::smtp {
    namespace detail {
        class session;
        struct access;
    }
    class server_info;

    // One connection to a server. It is made by create() and must be kept in a shared_ptr while commands are in
    // flight; the commands (see command) take it as their first argument and run one after another.
    class connection {
        friend struct detail::access;

        std::shared_ptr<detail::session> session_;

        explicit connection(std::shared_ptr<detail::session> session);

    public:
        // The port is 465 for security::tls, 587 for security::starttls and 25 for security::none if it is not given.
        // verify_certificate = false accepts any certificate of the server: anybody on the way can read the password.
        // Only for the development and for tests.
        // proxy.kind != none connects through a SOCKS5 / HTTP CONNECT proxy (S8); TLS is still to the target host.
        static std::shared_ptr<connection> create(boost::asio::io_context& io_context, const std::string& host,
            std::optional<uint16_t> port = std::nullopt, smtp::security security = smtp::security::tls,
            bool verify_certificate = true, proxy_options proxy = {});
        ~connection();

        // Connects and waits for the greeting of the server
        void async_connect(const status_lambda_t& callback);
        void disconnect();
        [[nodiscard]] bool connected() const;
        [[nodiscard]] bool authenticated() const;
        // The traffic is encrypted now
        [[nodiscard]] bool tls_active() const;
        [[nodiscard]] smtp::security security() const;
        // What the server can do; nullptr before start() and right after the switch to the encrypted state
        [[nodiscard]] std::shared_ptr<server_info> info() const;
        // How long the client waits for the answer to one command (30 seconds if it is not set); the connection is
        // closed after a time-out
        void reply_timeout(std::chrono::steady_clock::duration timeout);
        // How long the client waits for the reply after the whole message has been sent: the server checks the
        // message then (10 minutes if it is not set, as RFC 5321 advises). The data itself is sent in blocks, each of
        // them has reply_timeout().
        void data_timeout(std::chrono::steady_clock::duration timeout);
        // Prints the dialogue to the standard output (passwords are hidden)
        void debug(bool on);
        // security::none sends the password in the open: authenticate() refuses it until this flag is set. Use it only
        // in a trusted network (the server and the way to it are yours).
        void allow_insecure_auth(bool on);
    };
}

#endif //ASHPRENGER_MAIL_SMTP_CONNECTION_H
