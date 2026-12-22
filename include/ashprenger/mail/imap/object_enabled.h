// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 05.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_ENABLED_H
#define ASHPRENGER_MAIL_OBJECT_ENABLED_H

#include <memory>
#include <string>

#include <ashprenger/mail/imap/object.h>
#include <ashprenger/containers/vector.hpp>

namespace ashprenger::mail::imap {

    // The extensions that have been enabled by the ENABLE command. The object is a container of their names.
    class enabled : public object, public vector<std::string> {
        friend struct detail::access;

        enabled() : object(t_enabled) {}

    public:
        // {"ENABLED": [...]}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_ENABLED_H
