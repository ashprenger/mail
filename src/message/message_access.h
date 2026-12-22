// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The inner helpers of the shared message module (internal).
//

#ifndef ASHPRENGER_MAIL_MESSAGE_ACCESS_H
#define ASHPRENGER_MAIL_MESSAGE_ACCESS_H

#include <string>
#include <ashprenger/mail/message/message.h>
#include "render.h"

namespace ashprenger::mail::detail {
    struct access {
        // A new Message-ID with the domain of the sender
        static std::string new_message_id(const message& mail);
        // The text of the message for the server
        static rendered render(const message& mail, const render_options& options);
    };
}

#endif //ASHPRENGER_MAIL_MESSAGE_ACCESS_H
