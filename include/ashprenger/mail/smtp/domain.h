// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Domain API of the SMTP client: sending letters without EHLO/STARTTLS/AUTH/SASL details.
// The raw protocol layer stays in smtp::command and smtp::connection.
//

#ifndef ASHPRENGER_MAIL_SMTP_DOMAIN_H
#define ASHPRENGER_MAIL_SMTP_DOMAIN_H

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <ashprenger/mail/smtp/callbacks.h>
#include <ashprenger/mail/smtp/connection.h>
#include <ashprenger/mail/smtp/core.h>
#include <ashprenger/mail/smtp/outbox.h>
#include <ashprenger/mail/message/message.h>

namespace ashprenger::mail::smtp::domain {

    // Options of a new connection; the protocol handshake is done by connect()
    struct connection_options {
        security protection {security::tls};
        bool verify_certificate {true};
        proxy_options proxy {};
        bool allow_insecure_auth {false};
        std::chrono::steady_clock::duration reply_timeout {std::chrono::seconds(30)};
        std::chrono::steady_clock::duration data_timeout {std::chrono::minutes(10)};
    };

    std::shared_ptr<connection> create_connection(boost::asio::io_context& io, const std::string& host,
        std::optional<uint16_t> port, const connection_options& options = {});

    // Connects, greets (EHLO, and STARTTLS when configured), optionally logs in with the strongest mechanism the
    // server offers (SCRAM-SHA-256 -> CRAM-MD5 -> PLAIN -> LOGIN); user empty means no authentication.
    void connect(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& secret,
        const callback_t& callback, const std::string& client_name = {});
    // The same with an OAuth 2.0 token (OAUTHBEARER -> XOAUTH2)
    void connect_oauth(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& token,
        const callback_t& callback, const std::string& client_name = {});

    // Sends a letter and returns send_result (the raw TCP/SMTP details are hidden)
    void send(const std::shared_ptr<connection>& conn, const ::ashprenger::mail::message& mail, const callback_t& callback);
    void quit(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));

    // Account of the domain outbox: the SASL mechanism is chosen automatically from the server capabilities
    struct account {
        std::string host;
        std::optional<uint16_t> port;
        security protection {security::tls};
        bool verify_certificate {true};
        proxy_options proxy {};
        bool allow_insecure_auth {false};
        std::string client_name;
        std::string user;
        std::string secret;                 // password, or a token when oauth is true
        bool oauth {false};
    };
    std::shared_ptr<outbox> create_outbox(boost::asio::io_context& io, const account& where,
        unsigned connections = 1, const retry_policy& retry = {});

    // Domain classification of SMTP errors
    enum class error_kind { none, connection, authentication, recipient_refused, message_refused, temporary, timeout, invalid_argument, unknown };
    [[nodiscard]] error_kind classify(const error_code& ec);
}

#endif //ASHPRENGER_MAIL_SMTP_DOMAIN_H

namespace ashprenger::mail::smtp {
    // Explicit name for the asynchronous Domain API (the old name domain stays as an alias)
    namespace async_domain = domain;
}
