// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_METADATA_H
#define ASHPRENGER_MAIL_OBJECT_METADATA_H

#include <memory>
#include <optional>
#include <ashprenger/containers/unordered_map.hpp>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The notes that the server keeps for a folder or for the whole server (RFC 5464), e.g. "/private/comment".
    // The object is a container: the key is the name of the entry. The entries without a value are skipped.
    class metadata : public object, public unordered_map<std::string, std::string> {
        friend struct detail::access;

        metadata() : object(t_metadata) {}

    public:
        // {"METADATA": {"/private/comment": "..."}}
        [[nodiscard]] json::object as_json() const override;

        [[nodiscard]] std::optional<std::string> value(const std::string& entry) const;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_METADATA_H
