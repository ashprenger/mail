// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_ACL_RIGHTS_H
#define ASHPRENGER_MAIL_ACL_RIGHTS_H

#include <unordered_set>

#include <ashprenger/mail/imap/core.h>

namespace ashprenger::mail::imap {
    // The rights as a set
    using rights_t = std::unordered_set<right>;
}

#endif //ASHPRENGER_MAIL_ACL_RIGHTS_H
