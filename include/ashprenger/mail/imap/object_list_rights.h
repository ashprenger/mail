// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// LISTRIGHTS (RFC 4314): what rights can be granted to an account on a folder.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_LIST_RIGHTS_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_LIST_RIGHTS_H

#include <string>
#include <vector>
#include <ashprenger/mail/imap/acl_rights.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    class list_rights : public object {
        friend struct detail::access;

        std::string folder_;
        std::string identifier_;
        rights_t required_;
        std::vector<rights_t> groups_;

        list_rights() : object(t_list_rights) {}

    public:
        [[nodiscard]] const std::string& folder() const { return folder_; }
        [[nodiscard]] const std::string& identifier() const { return identifier_; }
        // The rights that are always granted with any other right
        [[nodiscard]] const rights_t& required() const { return required_; }
        // The groups of optional rights: at most one right of a group may be granted together
        [[nodiscard]] const std::vector<rights_t>& groups() const { return groups_; }
        // {"LISTRIGHTS": {"folder": "...", "identifier": "...", "required": "...", "groups": ["..."]}}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_LIST_RIGHTS_H
