// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The log of the library (internal side of ashprenger/mail/core/log.h)
//

#ifndef ASHPRENGER_MAIL_CORE_LOGGER_H
#define ASHPRENGER_MAIL_CORE_LOGGER_H

#include <cstddef>
#include <string_view>

#include <ashprenger/mail/core/log.h>

namespace ashprenger::mail::internal {
    [[nodiscard]] bool log_enabled(log_level level);
    void log(log_level level, std::string_view source, std::string_view text);

    // One line of the dialogue with the server ("C:" or "S:"), at log_level::debug, without the line end.
    // For a secret only the first visible_words words are shown, the rest becomes "<hidden>".
    void log_dialogue(std::string_view source, std::string_view direction, std::string_view text,
        bool secret = false, std::size_t visible_words = 0);
}

#endif //ASHPRENGER_MAIL_CORE_LOGGER_H
