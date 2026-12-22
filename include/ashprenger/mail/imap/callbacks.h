// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_CALLBACKS_H
#define ASHPRENGER_MAIL_IMAP_CALLBACKS_H

#include <ashprenger/mail/core/callbacks.h>
#include <ashprenger/mail/imap/errors.h>

namespace ashprenger::mail::imap {
    class object;

    // The three kinds of callbacks (see ashprenger/mail/core/callbacks.h); the objects are imap::object
    using mail::status_lambda_t;
    using mail::json_lambda_t;
    using object_lambda_t = mail::basic_object_lambda_t<object>;
    using callback_t = mail::basic_callback_t<object>;
}

#endif //ASHPRENGER_MAIL_IMAP_CALLBACKS_H
