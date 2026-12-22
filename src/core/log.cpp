// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The log of the library
//

#include "logger.h"

#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>

namespace ashprenger::mail {
    namespace {
        std::atomic<log_level> current_level {log_level::debug};
        std::mutex sink_mutex;
        log_sink_t& sink() {
            static log_sink_t instance;
            return instance;
        }
    }

    void set_log_sink(log_sink_t new_sink) {
        std::lock_guard lock(sink_mutex);
        sink() = std::move(new_sink);
    }

    void set_log_level(const log_level level) { current_level = level; }
    log_level get_log_level() { return current_level; }

    namespace internal {
        bool log_enabled(const log_level level) {
            return level != log_level::off && level >= current_level.load();
        }

        void log(const log_level level, const std::string_view source, const std::string_view text) {
            if (!log_enabled(level)) return;
            std::lock_guard lock(sink_mutex);
            if (sink()) sink()(level, source, text);
            else std::cout << source << ' ' << text << std::endl;
        }

        void log_dialogue(const std::string_view source, const std::string_view direction, std::string_view text,
            const bool secret, const std::size_t visible_words) {
            if (!log_enabled(log_level::debug)) return;
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);

            std::string line(direction);
            line.push_back(' ');
            if (!secret) {
                line.append(text);
            } else {
                // The words that may be seen (e.g. the tag and LOGIN), then nothing of the secret, not even its length.
                // A line that has no more words than that is hidden whole: all of it may be the secret.
                std::size_t end = 0;
                std::size_t words = 0;
                while (words < visible_words && end < text.size()) {
                    const auto space = text.find(' ', end);
                    if (space == std::string_view::npos) break;
                    end = space + 1;
                    ++words;
                }
                if (words == visible_words && end < text.size()) line.append(text.substr(0, end));
                line.append("<hidden>");
            }
            log(log_level::debug, source, line);
        }
    }
}
