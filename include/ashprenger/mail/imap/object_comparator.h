// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// COMPARATOR (RFC 5255, I18NLEVEL=2): the active comparator and the available ones.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_COMPARATOR_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_COMPARATOR_H

#include <memory>
#include <string>
#include <vector>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    class comparator : public object {
        friend struct detail::access;

        std::string active_;
        std::vector<std::string> available_;

        comparator() : object(t_comparator) {}

    public:
        [[nodiscard]] const std::string& active() const { return active_; }
        [[nodiscard]] const std::vector<std::string>& available() const { return available_; }
        // {"COMPARATOR": {"active": "i;basic", "available": [...]}}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_COMPARATOR_H
