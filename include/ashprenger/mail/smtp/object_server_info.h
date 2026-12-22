// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: what the server has told about itself.
//

#ifndef ASHPRENGER_MAIL_SMTP_OBJECT_SERVER_INFO_H
#define ASHPRENGER_MAIL_SMTP_OBJECT_SERVER_INFO_H

#include <cctype>
#include <optional>
#include <string>
#include <vector>
#include <ashprenger/containers/unordered_map.hpp>
#include <ashprenger/mail/smtp/core.h>
#include <ashprenger/mail/smtp/object.h>

namespace ashprenger::mail::smtp {
    namespace detail { struct access; }


    // The answer of the server to EHLO: its name and the things it can do (extensions). The object is a container:
    // the key is the name of an extension in upper case (STARTTLS, SIZE, AUTH, 8BITMIME ...), the value is
    // what follows the name ("PLAIN LOGIN XOAUTH2" for AUTH).
    class server_info : public object, public unordered_map<std::string, std::string> {
        friend struct detail::access;


        std::string domain_;
        std::string greeting_;

        server_info() : object(t_server_info) {}

    public:
        // {"SERVER_INFO": {"domain": "smtp.example.com", "extensions": {"SIZE": "35882577", ...}}}
        [[nodiscard]] json::object as_json() const override;

        // The name of the server and its welcome text
        [[nodiscard]] const std::string& domain() const;
        [[nodiscard]] const std::string& greeting() const;
        // The server supports the extension, e.g. has("PIPELINING")
        [[nodiscard]] bool has(const std::string& name) const;
        // What follows the name of the extension
        [[nodiscard]] std::optional<std::string> value(const std::string& name) const;
        // The server can switch the connection to the encrypted state
        [[nodiscard]] bool starttls() const;
        // The biggest message in bytes; empty if the server does not tell it
        [[nodiscard]] std::optional<uint64_t> size_limit() const;
        // The ways of authentication that the server accepts and the library knows
        [[nodiscard]] std::vector<auth_method> auth_methods() const;
        [[nodiscard]] bool supports(auth_method method) const;
    };
}

#endif //ASHPRENGER_MAIL_SMTP_OBJECT_SERVER_INFO_H
