// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_QUOTA_H
#define ASHPRENGER_MAIL_OBJECT_QUOTA_H

#include <memory>
#include <ashprenger/containers/vector.hpp>

#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // How much of a resource is used and how much the server allows
    struct quota_item {
        quota_kind kind;
        uint64_t usage {0};
        uint64_t limit {0};
    };

    // The limits of the account (RFC 2087). The object is a container of the limits; the resources that the
    // library does not know are skipped.
    class quota : public object, public vector<quota_item> {
        friend struct detail::access;

        quota() : object(t_quota) {}

    public:
        // {"QUOTA": [{"resource": "storage", "usage": 120, "limit": 1000}, ...]}
        [[nodiscard]] json::object as_json() const override;
        // Named accessors: the first limit of the given kind (0 if the server has not sent it)
        [[nodiscard]] uint64_t usage(quota_kind kind) const;
        [[nodiscard]] uint64_t limit(quota_kind kind) const;
        [[nodiscard]] uint64_t storage_usage() const;
        [[nodiscard]] uint64_t storage_limit() const;
        [[nodiscard]] uint64_t message_usage() const;
        [[nodiscard]] uint64_t message_limit() const;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_QUOTA_H
