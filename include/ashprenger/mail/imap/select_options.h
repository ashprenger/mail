// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Parameters of SELECT / EXAMINE: CONDSTORE, QRESYNC (RFC 7162), ANNOTATE (RFC 5257).
//

#ifndef ASHPRENGER_MAIL_IMAP_SELECT_OPTIONS_H
#define ASHPRENGER_MAIL_IMAP_SELECT_OPTIONS_H

#include <cstdint>
#include <optional>
#include <utility>
#include <ashprenger/mail/imap/message_set.h>

namespace ashprenger::mail::imap {

    // The last known state of the folder for QRESYNC (RFC 7162)
    struct qresync_parameters {
        uint64_t uid_validity {0};
        uint64_t mod_seq {0};
        std::optional<message_set> known_uids;                      // the UIDs the client has
        std::optional<std::pair<message_set, message_set>> seq_match; // (known sequence set, known UID set)
    };

    struct select_parameters {
        bool condstore {false};             // SELECT ... (CONDSTORE)
        bool annotate {false};              // SELECT ... (ANNOTATE) (RFC 5257)
        std::optional<qresync_parameters> qresync;  // SELECT ... (QRESYNC (...))
    };
}

#endif //ASHPRENGER_MAIL_IMAP_SELECT_OPTIONS_H
