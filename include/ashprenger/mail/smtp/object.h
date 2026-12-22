// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the base of the objects that the user gets.
//

#ifndef ASHPRENGER_MAIL_SMTP_OBJECT_H
#define ASHPRENGER_MAIL_SMTP_OBJECT_H

#include <ashprenger/json/json.hpp>
#include <ashprenger/mail/core/object.h>

namespace ashprenger::mail::smtp {

    // Everything that a command returns to the user derives from object: type() tells which class it is,
    // the user casts it to the real type; as_json() is the same data as JSON.
    class object : public mail::object_base {
    public:
        enum object_t {
            t_unknown,
            t_server_info,
            t_send_result
        };

    private:
        object_t type_ {t_unknown};

    protected:
        explicit object(const object_t type) : type_(type) {}

    public:

        [[nodiscard]] object_t type() const { return type_; }
    };
}

#endif //ASHPRENGER_MAIL_SMTP_OBJECT_H
