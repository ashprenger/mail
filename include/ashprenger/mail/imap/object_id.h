// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_ID_H
#define ASHPRENGER_MAIL_OBJECT_ID_H

#include <memory>
#include <string>
#include <ashprenger/containers/unordered_map.hpp>

#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The information about the server that has been given by the ID command (RFC 2971): name, version, vendor,
    // os, support-url and so on. The object is a container of the fields. The fields that the server has
    // sent as NIL are skipped.
    class id : public object, public unordered_map<std::string, std::string> {
        friend struct detail::access;

        id() : object(t_id) {}

    public:
        // {"ID": {"name": "Dovecot", "version": "2.3", ...}}
        [[nodiscard]] json::object as_json() const override;

        // The value of a field, e.g. value(id_field::name)
        [[nodiscard]] std::optional<std::string> value(id_field field) const;
        // The value of a field that the standard does not define, but the server has sent
        [[nodiscard]] std::optional<std::string> value(const std::string& field) const;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_ID_H
