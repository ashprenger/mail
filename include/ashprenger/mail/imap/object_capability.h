// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 18.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_CAPABILITY_H
#define ASHPRENGER_MAIL_IMAP_CAPABILITY_H

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <ashprenger/containers/vector.hpp>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap::objects {

    // The capabilities of the server. The object is a container of their names, e.g. "IMAP4rev2" is not in it:
    // see standard().
    class capability : public object, public vector<std::string> {
        friend struct detail::access;

        std::string standard_;
        std::unordered_set<std::string> names_set_;
        std::unordered_map<std::string, std::string> extensions_;

        capability() : object(t_capability) {}

    public:
        // {"CAPABILITY": {"standard": "IMAP4rev2", "items": [...], "values": {"AUTH": "PLAIN"}}}
        [[nodiscard]] json::object as_json() const override;

        // The version of the protocol
        [[nodiscard]] std::string standard() const;
        // True if the server supports the capability: has("THREAD") or has("THREAD=REFERENCES")
        [[nodiscard]] bool has(const std::string& name) const;
        // The value of a capability like AUTH=PLAIN
        [[nodiscard]] std::optional<std::string> value(const std::string& name) const;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_CAPABILITY_H
