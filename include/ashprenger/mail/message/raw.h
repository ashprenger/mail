// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Raw MIME/header layer of the message module (Advanced API): parse, serialize, custom headers and transforms.
// The main user API is the high-level mail::message (builder, replies, attachments, text preview).
//

#ifndef ASHPRENGER_MAIL_MESSAGE_RAW_H
#define ASHPRENGER_MAIL_MESSAGE_RAW_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ashprenger/mail/message/message.h>

namespace ashprenger::mail::raw {

    // Raw RFC 5322 + MIME text -> parsed message
    [[nodiscard]] std::optional<message> parse(std::string_view raw);

    // Rendered MIME text of the message (nullopt if the message is invalid)
    [[nodiscard]] std::optional<std::string> render(const message& mail);

    // Custom header (the library headers are refused; use setters or transform)
    message& header(message& mail, const std::string& name, const std::string& value);
    [[nodiscard]] std::optional<std::string> header(const message& mail, const std::string& name);
    message& remove_header(message& mail, const std::string& name);
    message& merge_headers(message& mail, const message& other);

    // Raw post-processing of the serialized message (DKIM/S/MIME/PGP)
    message& transform(message& mail, message::transform_t hook);

    // Explicit MIME type attachment (the high-level message::attach(filename, data) guesses it)
    message& attach(message& mail, const std::string& filename, const std::string& content_type, const std::string& data);
    [[nodiscard]] std::vector<std::string> parts_of_type(const message& mail, const std::string& content_type);

    [[nodiscard]] std::string digest(const message& mail);
}

#endif //ASHPRENGER_MAIL_MESSAGE_RAW_H
