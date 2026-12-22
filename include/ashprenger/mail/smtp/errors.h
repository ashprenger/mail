// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: errors.
//

#ifndef ASHPRENGER_MAIL_SMTP_ERRORS_H
#define ASHPRENGER_MAIL_SMTP_ERRORS_H

#include <string>
#include <type_traits>
#include <boost/asio/error.hpp>
#include <boost/system/error_code.hpp>
#include <ashprenger/mail/core/errors.h>

namespace ashprenger::mail::smtp {

    using mail::error_code;

    // Errors of the library. Network errors and time-outs are reported as the errors of Boost.Asio
    // (boost::asio::error::timed_out, operation_aborted, host_not_found ...), everything else is below.
    // Each value has a text for the user, see error_category().
    enum class errc {
        // The reply of the server (see from_reply)
        service_unavailable = 1,    // 421
        temporary_failure,          // other 4xx: try again later (see temporary())
        permanent_failure,          // other 5xx: do not repeat
        syntax_error,               // 500, 501, 502, 504
        bad_sequence,               // 503
        authentication_required,    // 530
        authentication_failed,      // 534, 535
        tls_required,               // 538
        mailbox_unavailable,        // 550
        user_not_local,             // 551
        exceeded_storage,           // 552
        mailbox_name_invalid,       // 553
        transaction_failed,         // 554
        protocol_error,             // the reply cannot be understood

        // The state of the session and the arguments
        not_connected,
        not_greeted,                // EHLO has not been done
        already_authenticated,
        tls_already_active,
        starttls_unsupported,
        auth_method_unsupported,
        invalid_argument,           // the message or an argument is wrong, nothing has been sent
        message_too_big,            // more than the server accepts (SIZE)
        no_recipient_accepted,      // the server has refused all the recipients
        smtputf8_unsupported,       // an address is not ASCII and the server does not take such addresses (SMTPUTF8)
        encryption_required,        // security::starttls, but the connection is not encrypted yet: call start()
        insecure_auth_refused       // security::none and allow_insecure_auth is off: the password would go in the open
    };

    constexpr const char* error_category_name(errc) { return "smtp"; }

    // The text for the user
    inline std::string error_text(const errc value) {
        switch (value) {
            case errc::service_unavailable: return "The server is not available now and closes the connection.";
            case errc::temporary_failure: return "A temporary failure has occurred. Try again later.";
            case errc::permanent_failure: return "The server has refused the request. Do not repeat it.";
            case errc::syntax_error: return "The server has not understood the command or its arguments.";
            case errc::bad_sequence: return "The server has refused the command in the current state.";
            case errc::authentication_required: return "The server requires authentication.";
            case errc::authentication_failed: return "Authentication failed: the user name, the password or the token is wrong.";
            case errc::tls_required: return "The server requires an encrypted connection.";
            case errc::mailbox_unavailable: return "The mailbox is unavailable or does not exist.";
            case errc::user_not_local: return "The recipient is not on this server.";
            case errc::exceeded_storage: return "The storage of the recipient or of the server is full.";
            case errc::mailbox_name_invalid: return "The address of a person is not allowed by the server.";
            case errc::transaction_failed: return "The server has refused the message.";
            case errc::protocol_error: return "The server has sent a reply that cannot be understood.";

            case errc::not_connected: return "There is no connection to the server.";
            case errc::not_greeted: return "The command requires the greeting (EHLO) first.";
            case errc::already_authenticated: return "The session is already authenticated.";
            case errc::tls_already_active: return "The connection is already encrypted.";
            case errc::starttls_unsupported: return "The server does not support STARTTLS.";
            case errc::auth_method_unsupported: return "The server does not support this way of authentication.";
            case errc::invalid_argument: return "The message or an argument is wrong, nothing has been sent.";
            case errc::message_too_big: return "The message is bigger than the server accepts.";
            case errc::no_recipient_accepted: return "The server has refused all the recipients.";
            case errc::smtputf8_unsupported: return "The server does not accept addresses with national characters (SMTPUTF8).";
            case errc::encryption_required: return "The connection is not encrypted: call start() (EHLO and STARTTLS) before sending a password or a message.";
            case errc::insecure_auth_refused: return "The connection is not encrypted and the password would go in the open. Set smtp::connection::allow_insecure_auth(true) if the network is trusted, or use security::starttls / security::tls.";
        }
        return "Unknown SMTP error.";
    }

    inline const boost::system::error_category& error_category() {
        return mail::category_of<errc>();
    }

    inline error_code make_error_code(const errc code) {
        return {static_cast<int>(code), error_category()};
    }

    // The error may pass if the same is tried later: a 4xx reply of the server, a lost or refused connection, a time-out
    inline bool temporary(const error_code& ec) {
        if (ec.category() == error_category())
            return ec.value() == static_cast<int>(errc::service_unavailable) || ec.value() == static_cast<int>(errc::temporary_failure)
                || ec.value() == static_cast<int>(errc::not_connected);
        namespace error = boost::asio::error;
        return ec == error::timed_out || ec == error::connection_reset || ec == error::connection_refused || ec == error::connection_aborted
            || ec == error::broken_pipe || ec == error::eof || ec == error::not_connected || ec == error::network_unreachable
            || ec == error::network_down || ec == error::host_unreachable || ec == error::host_not_found_try_again;
    }

}

template <>
struct boost::system::is_error_code_enum<ashprenger::mail::smtp::errc> : std::true_type {};

#endif //ASHPRENGER_MAIL_SMTP_ERRORS_H
