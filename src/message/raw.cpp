// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Raw MIME/header layer of the shared message module.
//

#include <ashprenger/mail/message/raw.h>

namespace ashprenger::mail::raw {
    std::optional<message> parse(const std::string_view raw) { return message::parse(raw); }
    std::optional<std::string> render(const message& mail) { return mail.to_raw(); }

    message& header(message& mail, const std::string& name, const std::string& value) { return mail.header(name, value); }
    std::optional<std::string> header(const message& mail, const std::string& name) { return mail.header(name); }
    message& remove_header(message& mail, const std::string& name) { return mail.remove_header(name); }
    message& merge_headers(message& mail, const message& other) { return mail.merge_headers(other); }
    message& transform(message& mail, message::transform_t hook) { return mail.transform(std::move(hook)); }

    message& attach(message& mail, const std::string& filename, const std::string& content_type, const std::string& data) {
        return mail.attach(filename, content_type, data);
    }

    std::vector<std::string> parts_of_type(const message& mail, const std::string& content_type) {
        return mail.parts_of_type(content_type);
    }

    std::string digest(const message& mail) { return mail.compute_digest(); }
}
