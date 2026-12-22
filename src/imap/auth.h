// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// AUTHENTICATE with SASL: the command and the continuations of the chosen mechanism (internal).
//

#ifndef ASHPRENGER_MAIL_IMAP_AUTH_H
#define ASHPRENGER_MAIL_IMAP_AUTH_H

#include <memory>
#include <string>

#include <ashprenger/mail/imap/core.h>
#include "request.h"

namespace ashprenger::mail::imap::detail {
    class session;

    // Builds the AUTHENTICATE command: the mechanism, the initial response if the server has SASL-IR, and the
    // answers to the continuation challenges of the mechanism
    std::shared_ptr<request> make_authenticate_request(const std::shared_ptr<session>& conn, auth_method method,
        const std::string& user, const std::string& secret, callback_t callback, process_lambda_t hook);
}

#endif //ASHPRENGER_MAIL_IMAP_AUTH_H
