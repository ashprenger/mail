// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the queue of outgoing messages with repetition.
//

#ifndef ASHPRENGER_MAIL_SMTP_OUTBOX_H
#define ASHPRENGER_MAIL_SMTP_OUTBOX_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <boost/asio/io_context.hpp>

#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/mail/smtp/callbacks.h>
#include <ashprenger/mail/smtp/core.h>
#include <ashprenger/mail/message/message.h>

namespace ashprenger::mail::smtp {
    namespace detail { class outbox_state; }

    // Where and as whom the outbox sends
    struct account {
        std::string host;
        std::optional<uint16_t> port;                   // the usual one for the security if it is not given
        smtp::security security {smtp::security::tls};
        bool verify_certificate {true};
        std::string client_name;                        // for EHLO; the address of the computer if it is empty
        std::optional<auth_method> method;           // empty: choose the strongest mechanism the server offers
        bool oauth {false};                         // use OAuth token (OAUTHBEARER/XOAUTH2) when method is empty
        std::string user;                               // empty: the server is used without authentication
        std::string secret;                             // the password or the token
        // security::none sends the password in the open: the connections of the outbox refuse to log in until this is
        // set (see connection::allow_insecure_auth)
        bool allow_insecure_auth {false};
        proxy_options proxy;                            // S8: empty kind = a direct connection
    };

    // How the outbox repeats a sending that has failed for a while (see temporary())
    struct retry_policy {
        unsigned attempts {5};                          // the tries of one message, the first one included
        std::chrono::steady_clock::duration first_delay {std::chrono::seconds(30)};
        double factor {2.0};
        std::chrono::steady_clock::duration max_delay {std::chrono::minutes(30)};

        // The pause before the try number `attempt` (2, 3 ...): first_delay * factor^(attempt - 2), not longer than
        // max_delay, ±10 % at random, so that many clients do not come back at the same moment
        [[nodiscard]] std::chrono::steady_clock::duration delay(unsigned attempt) const;
    };

    // A queue of messages for one account. It opens the connections itself (start, authenticate), up to `connections`
    // of them at once, sends the messages in the order they came, opens a connection again when it has been lost and
    // closes the connections that have nothing to do (idle_timeout). A message that has failed for a while (temporary())
    // is tried again after retry_policy::delay(); the recipients that the server has refused for a while (4xx) are tried
    // again without the ones that have got the message. The Message-ID stays the same in all the tries.
    //
    // The callback of send() is called once: with send_result when the message has been accepted for at least one
    // recipient (the refused ones are in rejected()), otherwise with the last error.
    class outbox {
        std::shared_ptr<detail::outbox_state> state_;

        explicit outbox(std::shared_ptr<detail::outbox_state> state);

    public:
        static std::shared_ptr<outbox> create(boost::asio::io_context& io_context, const account& where, unsigned connections = 1,
            const retry_policy& retry = {});
        // The messages that are still in the queue are sent; the callbacks are called
        ~outbox();

        void send(const ::ashprenger::mail::message& mail, const callback_t& callback = status_lambda_t(nullptr));
        // The messages that wait to be sent or to be tried again, and the ones being sent
        [[nodiscard]] std::size_t pending() const;
        // A connection without work is closed (QUIT) after this time (30 seconds if it is not set)
        void idle_timeout(std::chrono::steady_clock::duration timeout);
        // For the connections it opens, see connection
        void reply_timeout(std::chrono::steady_clock::duration timeout);
        void debug(bool on);
        // The queue is finished and the connections are closed; send() refuses new messages (errc::not_connected)
        void close();
    };
}

#endif //ASHPRENGER_MAIL_SMTP_OUTBOX_H
