// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_MESSAGE_SET_H
#define ASHPRENGER_MAIL_MESSAGE_SET_H

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <ashprenger/mail/imap/core.h>

namespace ashprenger::mail::imap {
    namespace detail { struct access; }

    // Which messages of a folder a command works with. The messages are told either by their UIDs or by their
    // numbers in the folder, never both:
    //   message_set::uid(5) | message_set::uid_range(10, 20)
    //   message_set::all_uids()
    // The UIDs are the better choice: the numbers change when a message is removed.
    class message_set {
        static constexpr uint64_t last_message = std::numeric_limits<uint64_t>::max();  // "*" of the protocol
        static constexpr bool valid_value(const uint64_t value) {
            return value == last_message || (value >= 1 && value <= max_number);
        }

        numbering by_;
        std::vector<std::pair<uint64_t, uint64_t>> ranges_;
        bool valid_ {true};

        explicit message_set(numbering by) : by_(by) {}
        static message_set make(numbering by, uint64_t first, uint64_t last);

    public:
        // UID and sequence numbers are 32-bit nz-number values (< 2^32)
        static constexpr uint64_t max_number = 4294967295ULL;
        static message_set uid(uint64_t id);
        static message_set uid_range(uint64_t first, uint64_t last);
        static message_set all_uids();
        static message_set sequence(uint64_t number);
        static message_set sequence_range(uint64_t first, uint64_t last);
        static message_set all_sequence();

        // The messages of any container of numbers, e.g. of the object found by SEARCH. The numbers are sorted and
        // joined into ranges: 1 2 3 7 is sent as "1:3,7".
        template <typename Container>
        static message_set uids(const Container& container);

        // UID ranges as the server has sent them (COPYUID/APPENDUID)
        static message_set from_uids(const std::vector<std::pair<uint64_t, uint64_t>>& ranges);

        // Both sets; they must be numbered in the same way
        [[nodiscard]] message_set operator|(const message_set& other) const;

        // The set as it is written in the protocol ("1:5,9,10:*")
        [[nodiscard]] std::string text() const { return str(); }

        [[nodiscard]] numbering by() const;
        // False for an empty set, for a mix of the UIDs and the numbers, and for a wrong range
        [[nodiscard]] bool valid() const;

    private:
        friend class command;
        friend struct detail::access;
        // The set as the protocol wants it: "1:5,9,10:*"
        [[nodiscard]] std::string str() const;
        // The set in parts whose text is not longer than max_length (a range is never cut): the servers limit
        // the length of the line of a command (Gmail to about 8 KB)
        [[nodiscard]] std::vector<message_set> split(std::size_t max_length) const;
    };

    inline message_set message_set::make(const numbering by, const uint64_t first, const uint64_t last) {
        message_set result(by);
        if (!valid_value(first) || !valid_value(last) || last < first) result.valid_ = false;
        result.ranges_.emplace_back(first, last);
        return result;
    }

    inline message_set message_set::uid(const uint64_t id) { return make(numbering::uid, id, id); }
    inline message_set message_set::uid_range(const uint64_t first, const uint64_t last) { return make(numbering::uid, first, last); }
    inline message_set message_set::all_uids() { return make(numbering::uid, 1, last_message); }
    inline message_set message_set::sequence(const uint64_t number) { return make(numbering::sequence, number, number); }
    inline message_set message_set::sequence_range(const uint64_t first, const uint64_t last) { return make(numbering::sequence, first, last); }
    inline message_set message_set::all_sequence() { return make(numbering::sequence, 1, last_message); }

    template <typename Container>
    message_set message_set::uids(const Container& container) {
        message_set result(numbering::uid);
        std::vector<std::pair<uint64_t, uint64_t>> ranges;
        if constexpr (requires { container.ranges(); })
            ranges.assign(container.ranges().begin(), container.ranges().end());     // found: its ranges as they are
        else
            for (const auto id : container) ranges.emplace_back(static_cast<uint64_t>(id), static_cast<uint64_t>(id));
        std::ranges::sort(ranges);
        for (const auto& [first, last] : ranges) {
            if (!valid_value(first) || !valid_value(last) || last < first) result.valid_ = false;
            if (!result.ranges_.empty() && result.ranges_.back().second != last_message && first <= result.ranges_.back().second + 1)
                result.ranges_.back().second = std::max(result.ranges_.back().second, last);
            else
                result.ranges_.emplace_back(first, last);
        }
        return result;
    }

    inline message_set message_set::from_uids(const std::vector<std::pair<uint64_t, uint64_t>>& ranges) {
        message_set result(numbering::uid);
        for (const auto& [first, last] : ranges) {
            if (first == 0 || last == 0 || first > max_number || last > max_number || last < first) result.valid_ = false;
            result.ranges_.emplace_back(first, last);
        }
        if (ranges.empty()) result.valid_ = false;
        return result;
    }

    inline message_set message_set::operator|(const message_set& other) const {
        message_set result(*this);
        if (by_ != other.by_) result.valid_ = false;
        result.valid_ = result.valid_ && other.valid_;
        result.ranges_.insert(result.ranges_.end(), other.ranges_.begin(), other.ranges_.end());
        return result;
    }

    inline numbering message_set::by() const { return by_; }

    inline bool message_set::valid() const { return valid_ && !ranges_.empty(); }

    inline std::string message_set::str() const {
        const auto number = [](const uint64_t value) { return value == last_message ? std::string("*") : std::to_string(value); };
        std::string result;
        for (const auto& [first, last] : ranges_) {
            if (!result.empty()) result += ',';
            result += number(first);
            if (last != first) result += ":" + number(last);
        }
        return result;
    }

    inline std::vector<message_set> message_set::split(const std::size_t max_length) const {
        std::vector<message_set> parts;
        std::size_t length = 0;
        for (const auto& range : ranges_) {
            message_set one(by_);
            one.ranges_.push_back(range);
            const auto added = one.str().size() + 1;
            if (parts.empty() || length + added > max_length) {
                parts.push_back(message_set(by_));
                parts.back().valid_ = valid_;
                length = 0;
            }
            parts.back().ranges_.push_back(range);
            length += added;
        }
        return parts;
    }
}

#endif //ASHPRENGER_MAIL_MESSAGE_SET_H
