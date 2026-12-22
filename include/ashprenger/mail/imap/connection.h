// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 01.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_CONNECTION_H
#define ASHPRENGER_MAIL_IMAP_CONNECTION_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <boost/asio/io_context.hpp>

#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/subscription.h>

namespace ashprenger::mail::imap {
    namespace detail {
        class session;
        struct access;
    }
    namespace objects { class capability; }

    // The connection to an IMAP server. It is made by create() and must be kept in a shared_ptr while commands
    // are in flight; the commands (see command) take it as their first argument.
    class connection {
        friend struct detail::access;

        std::shared_ptr<detail::session> session_;
        security security_ {security::tls};

        explicit connection(std::shared_ptr<detail::session> session, security protection = security::tls);

    public:
        // The port is 993 with TLS and 143 without it, if it is not given.
        // verify_certificate = false accepts any certificate of the server: anybody on the way can read the password.
        // Only for the development and for tests.
        // proxy.kind != none connects through a SOCKS5 / HTTP CONNECT proxy (S8); TLS is still to the target host.
        static std::shared_ptr<connection> create(boost::asio::io_context& io_context, const std::string& host,
            std::optional<uint16_t> port = std::nullopt, bool ssl = true, bool verify_certificate = true,
            proxy_options proxy = {});
        // The same with the way the connection is protected: tls (993), starttls (143, call command::starttls),
        // or none (143)
        static std::shared_ptr<connection> create(boost::asio::io_context& io_context, const std::string& host,
            std::optional<uint16_t> port, security security, bool verify_certificate = true,
            proxy_options proxy = {});
        ~connection();

        void async_connect(const status_lambda_t& callback);
        void disconnect();
        [[nodiscard]] bool tls_active() const;
        [[nodiscard]] security protection() const;

        // Connects again after the connection has been lost or closed: logs in as the last successful LOGIN or
        // AUTHENTICATE did (the connection keeps its arguments, the password included, in memory) and selects
        // the folder that was selected. The folder objects stay valid. The commands that were waiting for an
        // answer when the connection was lost have got an error; they are not sent again.
        void reconnect(const status_lambda_t& callback);
        // With on, a lost connection is restored by itself, as reconnect() does: the attempts are made after
        // 1, 2, 4, 8, 16 and 30 seconds. on_reconnected gets the result (the error of the last attempt).
        // The commands given before it has been called are refused with not_connected or not_logged_in.
        // disconnect() and LOGOUT do not start it.
        void auto_reconnect(bool on, const status_lambda_t& on_reconnected = nullptr);

        // Overall time the user is ready to wait for one command (from queueing to the answer); default 10 s
        void command_timeout(std::chrono::steady_clock::duration timeout);
        [[nodiscard]] std::chrono::steady_clock::duration command_timeout() const;

        // Invisible IDLE: the selected folder is listened to automatically while no commands are running.
        // On by default; disable it only for the raw/advanced scenarios (e.g. manual IDLE or NOTIFY).
        void auto_idle(bool on);
        [[nodiscard]] bool auto_idle() const;

        // The connection has been lost or closed: the reason and the text of the server/error. The callback is
        // called after the connection is closed and before the first attempt of auto_reconnect.
        // on_* subscribes a callback that lives until nullptr is passed or the connection is destroyed; several
        // callbacks may be subscribed at once. subscribe_* returns a subscription: its destruction/reset()
        // removes only that callback.
        void on_disconnected(disconnect_callback_t callback);
        // The server has sent an untagged BYE with this text (also during LOGOUT)
        void on_bye(bye_callback_t callback);
        void on_untagged(untagged_callback_t callback);
        [[nodiscard]] subscription subscribe_disconnected(disconnect_callback_t callback);
        [[nodiscard]] subscription subscribe_bye(bye_callback_t callback);
        [[nodiscard]] subscription subscribe_untagged(untagged_callback_t callback);
        [[nodiscard]] subscription subscribe_reconnected(std::function<void()> callback);

        [[nodiscard]] bool connected() const;
        [[nodiscard]] bool authenticated() const;

        // What the server can do, as it has last told it (after CAPABILITY or the login); nullptr before that
        [[nodiscard]] std::shared_ptr<objects::capability> capability() const;

        // The character that separates the levels of the folders, e.g. '/' in "Work/2026"
        [[nodiscard]] char separator() const;
        void separator(char sep);

        // Prints the dialogue to the standard output (off by default). LOGIN and AUTHENTICATE are shown without
        // their arguments: the passwords and the tokens are hidden.
        void debug(bool on);
    };
}

#endif //ASHPRENGER_MAIL_IMAP_CONNECTION_H
