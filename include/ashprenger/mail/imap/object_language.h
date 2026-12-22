// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// LANGUAGE (RFC 5255): the language tags returned by the LANGUAGE command.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_LANGUAGE_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_LANGUAGE_H

#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The LANGUAGE response (RFC 5255, section 3.3). A response with a single tag means that the server has
    // switched the active language; a response with several tags is the list of the supported languages and
    // does not change the active language.
    class languages : public object {
        friend struct detail::access;

        std::vector<std::string> tags_;

        languages() : object(t_languages) {}

    public:
        // All tags of the response in the order of the server
        [[nodiscard]] const std::vector<std::string>& tags() const;
        [[nodiscard]] bool empty() const;
        [[nodiscard]] std::size_t size() const;
        // The active language: the only tag of a switch response; nullopt for the list of supported languages
        [[nodiscard]] std::optional<std::string> active() const;
        // The languages the server supports: the tags of a list response; empty for a switch response
        [[nodiscard]] std::vector<std::string> available() const;
        // {"LANGUAGE": ["en", "de"]}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_LANGUAGE_H
