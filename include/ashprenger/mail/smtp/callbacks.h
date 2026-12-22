// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the three kinds of callbacks, as in the IMAP client.
//

#ifndef ASHPRENGER_MAIL_SMTP_CALLBACKS_H
#define ASHPRENGER_MAIL_SMTP_CALLBACKS_H

#include <ashprenger/mail/core/callbacks.h>
#include <ashprenger/mail/smtp/errors.h>

namespace ashprenger::mail::smtp {
    class object;

    // The three kinds of callbacks (see ashprenger/mail/core/callbacks.h); the objects are smtp::object
    using mail::status_lambda_t;
    using mail::json_lambda_t;
    using object_lambda_t = mail::basic_object_lambda_t<object>;
    using callback_t = mail::basic_callback_t<object>;
}

#endif //ASHPRENGER_MAIL_SMTP_CALLBACKS_H
