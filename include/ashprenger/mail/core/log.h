// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The log of the library. Everything the clients write goes through one place: the user chooses the level and
// where it goes (the standard output by default). Passwords and tokens never reach the log.
//

#ifndef ASHPRENGER_MAIL_CORE_LOG_H
#define ASHPRENGER_MAIL_CORE_LOG_H

#include <functional>
#include <string_view>

namespace ashprenger::mail {
    enum class log_level { trace, debug, info, warning, error, off };

    // source is "imap" or "smtp"; the dialogue with the server (connection::debug(true)) comes at log_level::debug
    // as "C: ..." and "S: ..." lines
    using log_sink_t = std::function<void(log_level level, std::string_view source, std::string_view text)>;

    // nullptr returns to the standard output. The sink is called from the threads of the io_context.
    void set_log_sink(log_sink_t sink);
    // The messages below the level are dropped; debug by default
    void set_log_level(log_level level);
    [[nodiscard]] log_level get_log_level();
}

#endif //ASHPRENGER_MAIL_CORE_LOG_H
