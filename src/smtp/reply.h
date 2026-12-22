// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the reply of the server (internal).
//

#ifndef ASHPRENGER_MAIL_SMTP_REPLY_H
#define ASHPRENGER_MAIL_SMTP_REPLY_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ashprenger/mail/smtp/errors.h>

namespace ashprenger::mail::smtp::detail {

    // A reply is one or more lines "250-text" ... "250 text" that have the same three-digit code
    struct reply {
        int code {0};
        std::vector<std::string> lines;     // the text of the lines without the code

        // All the lines in one text
        [[nodiscard]] std::string text() const {
            std::string result;
            for (const auto& line : lines) {
                if (!result.empty()) result.push_back('\n');
                result.append(line);
            }
            return result;
        }
        [[nodiscard]] bool positive() const { return code >= 200 && code < 400; }
        // The enhanced code at the beginning of the text (RFC 3463, "5.1.1"), empty if there is none
        [[nodiscard]] std::string status() const {
            if (lines.empty()) return {};
            const std::string_view text = lines.front();
            if (text.size() < 5 || (text[0] != '2' && text[0] != '4' && text[0] != '5') || text[1] != '.') return {};
            std::size_t i = 2;
            const auto number = [&] {
                const auto start = i;
                while (i < text.size() && i - start < 3 && text[i] >= '0' && text[i] <= '9') ++i;
                return i > start;
            };
            if (!number() || i >= text.size() || text[i] != '.') return {};
            ++i;
            if (!number() || (i < text.size() && text[i] != ' ')) return {};
            return std::string(text.substr(0, i));
        }
    };

    // One line of a reply
    struct reply_line {
        int code {0};
        bool last {true};
        std::string text;
    };

    inline std::optional<reply_line> parse_reply_line(const std::string_view line) {
        if (line.size() < 3) return std::nullopt;
        int code = 0;
        for (size_t i = 0; i < 3; ++i) {
            if (line[i] < '0' || line[i] > '9') return std::nullopt;
            code = code * 10 + (line[i] - '0');
        }
        if (line.size() == 3) return reply_line {code, true, {}};
        if (line[3] != ' ' && line[3] != '-') return std::nullopt;
        return reply_line {code, line[3] == ' ', std::string(line.substr(4))};
    }

    // The error that fits the code of a negative reply (4xx, 5xx)
    inline errc from_reply(const int code) {
        switch (code) {
            case 421: return errc::service_unavailable;
            case 550: return errc::mailbox_unavailable;
            case 552: return errc::exceeded_storage;
            case 500: case 501: case 502: case 504: return errc::syntax_error;
            case 503: return errc::bad_sequence;
            case 530: return errc::authentication_required;
            case 534: case 535: return errc::authentication_failed;
            case 538: return errc::tls_required;
            case 551: return errc::user_not_local;
            case 553: return errc::mailbox_name_invalid;
            case 554: return errc::transaction_failed;
            default: return code >= 500 ? errc::permanent_failure : errc::temporary_failure;
        }
    }
}

#endif //ASHPRENGER_MAIL_SMTP_REPLY_H
