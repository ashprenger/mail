// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The common base of everything that the commands of the clients return.
//

#ifndef ASHPRENGER_MAIL_CORE_OBJECT_H
#define ASHPRENGER_MAIL_CORE_OBJECT_H

#include <ashprenger/json/json.hpp>

namespace ashprenger::mail {
    class object_base {
    public:
        virtual ~object_base() = default;
        // The data of the object as JSON
        [[nodiscard]] virtual json::object as_json() const { return {}; }

    protected:
        object_base() = default;
        object_base(const object_base&) = default;
        object_base& operator=(const object_base&) = default;
    };
}

#endif //ASHPRENGER_MAIL_CORE_OBJECT_H
