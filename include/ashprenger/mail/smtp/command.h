// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the commands.
//

#ifndef ASHPRENGER_MAIL_SMTP_COMMAND_H
#define ASHPRENGER_MAIL_SMTP_COMMAND_H

#include <functional>
#include <memory>
#include <string>
#include <ashprenger/mail/smtp/callbacks.h>
#include <ashprenger/mail/smtp/connection.h>
#include <ashprenger/mail/smtp/core.h>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/smtp/object.h>
#include <ashprenger/mail/smtp/object_send_result.h>
#include <ashprenger/mail/smtp/object_server_info.h>

namespace ashprenger::mail::smtp {

    // The user gets the result in one of three ways:
    //   status_lambda_t - only the result of the command;
    //   object_lambda_t - the result and the object that the command has produced (object::type() tells which one,
    //                     the user casts it to the real type, e.g. server_info after start());
    //   json_lambda_t   - the result and the JSON of the produced object (object::as_json()).
    // The commands do not block: they return at once, the callback is called when the server has answered.
    // The commands of one connection run one after another in the order they were given, so the next one can be given
    // without waiting for the previous one.
    //
    // The usual way:  connect (connection::async_connect) -> start -> authenticate -> send ... -> quit
    class command {


    public:
        // Introduces the client to the server (EHLO) and, for security::starttls, switches the connection to the
        // encrypted state (STARTTLS) and introduces the client again. The server will not be used without encryption
        // if it was asked for it: the command fails with errc::starttls_unsupported. Returns server_info.
        // client_name is the name of the computer of the client, e.g. its domain; "localhost" if it is empty.
        static void start(const std::shared_ptr<connection>& conn, const std::string& client_name, const callback_t& callback = status_lambda_t(nullptr));

        // EHLO only. Returns server_info.
        static void ehlo(const std::shared_ptr<connection>& conn, const std::string& client_name, const callback_t& callback = status_lambda_t(nullptr));

        // STARTTLS only; EHLO must be done again after it.
        static void starttls(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));

        // Logs in. For auth_method::oauth the secret is the access token, otherwise it is the password.
        static void authenticate(const std::shared_ptr<connection>& conn, auth_method method, const std::string& user,
            const std::string& secret, const callback_t& callback = status_lambda_t(nullptr));

        // Sends the message to all its recipients. Returns send_result. The command succeeds if the server has
        // accepted the message for at least one recipient; the ones that were refused are in send_result::rejected().
        // The message is the shared ashprenger::mail::message: a built one, reply()/forward()/resend(), or parsed.
        static void send(const std::shared_ptr<connection>& conn, const ::ashprenger::mail::message& mail, const callback_t& callback);

        static void noop(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        // Cancels a mail transaction that has been started (sending does it itself when it fails)
        static void reset(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        // Ends the session politely and closes the connection
        static void quit(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
    };
}

#endif //ASHPRENGER_MAIL_SMTP_COMMAND_H
