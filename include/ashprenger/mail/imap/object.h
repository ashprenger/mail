// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 25.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_H

#include <memory>

#include <ashprenger/json/json.hpp>
#include <ashprenger/mail/core/object.h>
#include <ashprenger/mail/imap/callbacks.h>

namespace ashprenger::mail::imap {

    namespace detail { struct access; }     // the library builds the objects from the answers of the server

    // Everything that a command returns to the user derives from object: type() tells which class it is,
    // the user casts it to the real type; as_json() is the same data as JSON.
    class object : public mail::object_base {
    public:
        enum object_t {
            t_capability,
            t_folder_node,
            t_enabled,
            t_flags,
            t_permanent_flags,
            t_folder,
            t_id,
            t_folder_status,
            t_namespaces,
            t_found,
            t_message,
            t_messages,
            t_quota,
            t_acl,
            t_my_rights,
            t_metadata,
            t_threads,
            t_uidplus,
            t_languages,
            t_conversions,
            t_converted,
            t_comparator,
            t_list_rights
        };

    private:
        object_t type_;

    protected:
        explicit object(object_t object_type) : type_(object_type) {}

    public:

        [[nodiscard]] object_t type() const { return type_; }
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_H
