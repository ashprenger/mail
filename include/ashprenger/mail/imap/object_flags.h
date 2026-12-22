// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 07.12.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_FLAGS_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_FLAGS_H

#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/object.h>
#include <ashprenger/containers/unordered_set.hpp>

namespace ashprenger::mail::imap {
    // The flags of the messages of a folder: the system flags are the elements of the container,
    // all the other ones are keywords.
    class flags : public flag, public object, public unordered_set<flag::flag_t> {
        friend struct detail::access;

        std::unordered_set<std::string> keywords_;   // all the other flags, as the server has sent them

        explicit flags(const object_t object_type) : object(object_type) {}

    public:
        // {"FLAGS": {"flags": ["\\Seen", ...], "keywords": ["$Forwarded", ...]}}
        [[nodiscard]] json::object as_json() const override;

        std::unordered_set<std::string>& keywords();
        [[nodiscard]] bool contains_keyword(const std::string& keyword) const;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_FLAGS_H
