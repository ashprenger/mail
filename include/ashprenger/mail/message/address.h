// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The address of a person, the same in both clients.
//

#ifndef ASHPRENGER_MAIL_CORE_ADDRESS_H
#define ASHPRENGER_MAIL_CORE_ADDRESS_H

#include <string>

namespace ashprenger::mail {
    struct address {
        std::string name;       // may be empty
        std::string email;      // anna@example.com
    };
}

#endif //ASHPRENGER_MAIL_CORE_ADDRESS_H
