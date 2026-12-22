// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// String and date helpers shared by the message module and the protocol clients (internal).
//

#ifndef ASHPRENGER_MAIL_CORE_STRING_UTILS_H
#define ASHPRENGER_MAIL_CORE_STRING_UTILS_H

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace ashprenger::mail::internal {
    inline bool iequals(const std::string_view a, const std::string_view b) {
        return a.size() == b.size() && std::ranges::equal(a, b, [](const unsigned char x, const unsigned char y) {
            return std::toupper(x) == std::toupper(y);
        });
    }

    inline std::string to_upper(const std::string_view text) {
        std::string out(text);
        std::ranges::transform(out, out.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return out;
    }

    inline std::string to_lower(const std::string_view text) {
        std::string out(text);
        std::ranges::transform(out, out.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    // IMAP date/time: 17-Jul-1996 02:44:25 -0700 (INTERNALDATE, SAVEDATE)
    inline std::optional<std::chrono::sys_seconds> parse_imap_date(const std::string_view value) {
        static constexpr std::string_view months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const std::string text(value);
        int day = 0, year = 0, hour = 0, minute = 0, second = 0, zone_hours = 0, zone_minutes = 0;
        char month[4] = {}, sign = '+';
        if (std::sscanf(text.c_str(), " %d-%3s-%d %d:%d:%d %c%2d%2d", &day, month, &year, &hour, &minute, &second,
            &sign, &zone_hours, &zone_minutes) != 9) return std::nullopt;

        unsigned month_number = 0;
        for (unsigned i = 0; i < 12; ++i)
            if (iequals(month, months[i])) month_number = i + 1;
        const std::chrono::year_month_day date {std::chrono::year(year), std::chrono::month(month_number),
            std::chrono::day(static_cast<unsigned>(day))};
        if (!month_number || !date.ok()) return std::nullopt;

        const auto offset = std::chrono::hours(zone_hours) + std::chrono::minutes(zone_minutes);
        return std::chrono::sys_days(date) + std::chrono::hours(hour) + std::chrono::minutes(minute)
            + std::chrono::seconds(second) - (sign == '-' ? -offset : offset);
    }
}

#endif //ASHPRENGER_MAIL_CORE_STRING_UTILS_H
