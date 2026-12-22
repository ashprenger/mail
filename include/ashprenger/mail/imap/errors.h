// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_ERRORS_H
#define ASHPRENGER_MAIL_IMAP_ERRORS_H

#include <string>
#include <type_traits>
#include <boost/system/error_code.hpp>
#include <ashprenger/mail/core/errors.h>

namespace ashprenger::mail::imap {
    using mail::error_code;

    // Errors of the library. Network errors and time-outs are reported as the errors of Boost.Asio
    // (boost::asio::error::timed_out, operation_aborted, host_not_found ...), everything else is below.
    // Each value has a text for the user, see error_category().
    enum class errc {
        // The answer of the server
        no = 1,                 // NO without a known code
        bad,                    // BAD without a known code
        protocol_error,         // the answer cannot be parsed

        // The state of the session
        not_connected,
        not_logged_in,
        already_logged_in,
        not_selected,
        folder_closed,
        invalid_argument,
        encryption_required,
        starttls_unsupported,
        tls_already_active,
        auth_method_unsupported,
        capability_missing,
        login_disabled,
        timeout,
        notification_overflow,

        // Response codes of NO and BAD (IANA registry "IMAP Response Codes", RFC 9051 and the extensions)
        alert,
        already_exists,
        annotate,
        authentication_failed,
        authorization_failed,
        bad_charset,
        bad_comparator,
        bad_event,
        bad_url,
        cannot,
        client_bug,
        compression_active,
        contact_admin,
        corruption,
        expired,
        expunge_issued,
        has_children,
        in_progress,
        in_use,
        limit,
        max_convert_messages,
        max_convert_parts,
        metadata,
        modified,
        no_perm,
        nonexistent,
        no_update,
        not_saved,
        over_quota,
        parse,
        privacy_required,
        referral,
        server_bug,
        temp_fail,
        too_big,
        too_few,
        too_many,
        try_create,
        uid_required,
        unavailable,
        undefined_filter,
        unknown_cte,
        use_attr
    };

    constexpr const char* error_category_name(errc) { return "imap"; }

    // The text for the user
    inline std::string error_text(const errc value) {
        switch (value) {
            case errc::no: return "The server has refused the command.";
            case errc::bad: return "The server has not understood the command.";
            case errc::protocol_error: return "The server has sent a response that cannot be understood.";

            case errc::not_connected: return "There is no connection to the server.";
            case errc::not_logged_in: return "The command requires authentication.";
            case errc::already_logged_in: return "The session is already authenticated.";
            case errc::not_selected: return "The command requires a selected folder.";
            case errc::folder_closed: return "The folder has been closed and can no longer be used.";
            case errc::invalid_argument: return "An argument of the command is empty or contains characters that cannot be sent.";
            case errc::encryption_required: return "The connection is not encrypted: call starttls() or use security::tls.";
            case errc::starttls_unsupported: return "The server or the connection does not support STARTTLS.";
            case errc::tls_already_active: return "The connection is already encrypted.";
            case errc::auth_method_unsupported: return "The server does not offer this way to log in.";
            case errc::capability_missing: return "The server or the protocol version does not support this command or option.";
            case errc::login_disabled: return "The server disables LOGIN (LOGINDISABLED); use AUTHENTICATE.";
            case errc::timeout: return "The command has not completed within the allowed time.";
            case errc::notification_overflow: return "The server cannot provide the requested notifications: the subscription is too expensive.";

            case errc::alert: return "The server has sent an alert that must be shown to the user.";
            case errc::already_exists: return "The folder already exists.";
            case errc::annotate: return "The server has refused the annotation operation.";
            case errc::authentication_failed: return "Authentication failed: the user name or the password is wrong.";
            case errc::authorization_failed: return "Authorization failed: the account is not allowed to act as the requested user.";
            case errc::bad_charset: return "The server does not support the requested character set.";
            case errc::bad_comparator: return "The server does not support the requested comparator.";
            case errc::bad_event: return "The server does not support the requested notification event.";
            case errc::bad_url: return "The URL is invalid or cannot be resolved by the server.";
            case errc::cannot: return "The server cannot perform the requested operation.";
            case errc::client_bug: return "The server reports that the command was invalid in the current state.";
            case errc::compression_active: return "Compression is already active on the connection.";
            case errc::contact_admin: return "Contact the administrator of the server to resolve the problem.";
            case errc::corruption: return "The server reports that the data of the mailbox is corrupted.";
            case errc::expired: return "The credentials have expired.";
            case errc::expunge_issued: return "Messages were expunged by another session while the command was running.";
            case errc::has_children: return "The folder has subfolders, so the operation is not possible.";
            case errc::in_progress: return "The previous command is still in progress.";
            case errc::in_use: return "The resource is being used by another session.";
            case errc::limit: return "A limit of the server has been exceeded.";
            case errc::max_convert_messages: return "Too many messages were requested for the conversion.";
            case errc::max_convert_parts: return "Too many message parts were requested for the conversion.";
            case errc::metadata: return "The server has refused the metadata operation.";
            case errc::modified: return "Some messages were modified after the given modification sequence.";
            case errc::no_perm: return "The account has no permission to perform the operation.";
            case errc::nonexistent: return "The folder or the message does not exist.";
            case errc::no_update: return "The result of the search cannot be updated.";
            case errc::not_saved: return "The result of the search could not be saved.";
            case errc::over_quota: return "The quota of the account has been exceeded.";
            case errc::parse: return "The server could not parse the message.";
            case errc::privacy_required: return "A secure connection is required to perform the operation.";
            case errc::referral: return "The server has referred the account to another server.";
            case errc::server_bug: return "The server has met an internal error.";
            case errc::temp_fail: return "A temporary failure has occurred. Try again later.";
            case errc::too_big: return "The message or the data is too big.";
            case errc::too_few: return "The command contains too few items or arguments.";
            case errc::too_many: return "The server has reached the maximum number of items (for example annotations or connections).";
            case errc::try_create: return "The folder does not exist, but it can be created.";
            case errc::uid_required: return "Message sequence numbers cannot be used. Use UIDs instead.";
            case errc::unavailable: return "The service is temporarily unavailable.";
            case errc::undefined_filter: return "The named filter is not defined.";
            case errc::unknown_cte: return "The server does not know the content transfer encoding of the message.";
            case errc::use_attr: return "The special-use attribute of the folder cannot be set.";
        }
        return "Unknown IMAP error.";
    }

    inline const boost::system::error_category& error_category() {
        return mail::category_of<errc>();
    }

    inline error_code make_error_code(const errc code) {
        return {static_cast<int>(code), error_category()};
    }
}

template <>
struct boost::system::is_error_code_enum<ashprenger::mail::imap::errc> : std::true_type {};

#endif //ASHPRENGER_MAIL_IMAP_ERRORS_H
