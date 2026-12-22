// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_NAMESPACES_H
#define ASHPRENGER_MAIL_OBJECT_NAMESPACES_H

#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // One namespace of the folders: the prefix of their names and the character that separates the levels
    // of the hierarchy (empty for a flat one).
    struct namespace_info {
        std::string prefix;
        std::optional<char> delimiter;
    };

    // The namespaces of the folders of the server (RFC 2342): the folders of the user, of the other users
    // and the shared ones. Any of the lists can be empty.
    class namespaces : public object {
        friend struct detail::access;

        std::vector<namespace_info> personal_;
        std::vector<namespace_info> other_users_;
        std::vector<namespace_info> shared_;

        namespaces() : object(t_namespaces) {}

    public:
        // {"NAMESPACE": {"personal": [{"prefix": "", "delimiter": "/"}], "other_users": [], "shared": []}}
        [[nodiscard]] json::object as_json() const override;

        [[nodiscard]] const std::vector<namespace_info>& personal() const;
        [[nodiscard]] const std::vector<namespace_info>& other_users() const;
        [[nodiscard]] const std::vector<namespace_info>& shared() const;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_NAMESPACES_H
