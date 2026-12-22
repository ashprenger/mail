// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_ACL_H
#define ASHPRENGER_MAIL_OBJECT_ACL_H

#include <memory>
#include <unordered_set>
#include <ashprenger/containers/unordered_map.hpp>
#include <ashprenger/containers/unordered_set.hpp>

#include <ashprenger/mail/imap/acl_rights.h>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The rights of the accounts to a folder (RFC 4314). The object is a container: the key is the name of the
    // account (or of a group), the value is the set of its rights.
    class acl : public object, public unordered_map<std::string, rights_t> {
        friend struct detail::access;

        acl() : object(t_acl) {}

    public:
        // {"ACL": {"anna": "lrswi", "anyone": "lr"}}
        [[nodiscard]] json::object as_json() const override;
    };

    // My own rights to a folder
    class my_rights : public object, public unordered_set<right> {
        friend struct detail::access;

        my_rights() : object(t_my_rights) {}

    public:
        // {"MYRIGHTS": "lrswi"}
        [[nodiscard]] json::object as_json() const override;
    };

}

#endif //ASHPRENGER_MAIL_OBJECT_ACL_H
