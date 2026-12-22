// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_FOUND_H
#define ASHPRENGER_MAIL_OBJECT_FOUND_H

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The result of the SEARCH, SORT and ESEARCH commands: the numbers (or the UIDs, as the command has been asked)
    // of the messages that fit the criteria, in the order of the server. The object is a container of them; it is
    // empty if nothing has been found. The numbers are kept as ranges of neighbours ("ALL 1:1000000" of ESEARCH is
    // one range, not a million numbers) and are given one by one when the container is walked.
    class found : public object {
        friend struct detail::access;

    public:
        struct partial_slice {
            uint64_t first {0}, last {0};                       // the asked range of result positions
            std::vector<std::pair<uint64_t, uint64_t>> ranges;  // the numbers found in it
        };

    private:
        std::vector<std::pair<uint64_t, uint64_t>> ranges_;     // first..last, in the order of the server
        std::vector<std::size_t> before_;                       // how many numbers are before each range
        std::size_t size_ {0};
        std::optional<std::string> tag_;                        // the tag of the SEARCH command (ESEARCH)
        bool uid_flag_ {false};                                 // the numbers are UIDs (ESEARCH with UID)
        std::optional<uint64_t> min_, max_, count_;             // ESEARCH return data
        std::vector<partial_slice> partials_;

        found() : object(t_found) {}
        void add(uint64_t first, uint64_t last);

    public:
        using value_type = uint64_t;
        using size_type = std::size_t;

        class const_iterator {
            const std::vector<std::pair<uint64_t, uint64_t>>* ranges_ {nullptr};
            std::size_t range_ {0};
            uint64_t number_ {0};
            friend class found;
            const_iterator(const std::vector<std::pair<uint64_t, uint64_t>>* ranges, const std::size_t range)
                : ranges_(ranges), range_(range), number_(range < ranges->size() ? (*ranges)[range].first : 0) {}
        public:
            using iterator_concept = std::forward_iterator_tag;
            using iterator_category = std::forward_iterator_tag;
            using value_type = uint64_t;
            using difference_type = std::ptrdiff_t;
            using reference = uint64_t;
            using pointer = void;

            const_iterator() = default;
            uint64_t operator*() const { return number_; }
            const_iterator& operator++() {
                if (number_ == (*ranges_)[range_].second) {
                    ++range_;
                    number_ = range_ < ranges_->size() ? (*ranges_)[range_].first : 0;
                } else
                    ++number_;
                return *this;
            }
            const_iterator operator++(int) { auto copy = *this; ++*this; return copy; }
            bool operator==(const const_iterator& other) const { return range_ == other.range_ && number_ == other.number_; }
        };
        using iterator = const_iterator;

        [[nodiscard]] const_iterator begin() const { return {&ranges_, 0}; }
        [[nodiscard]] const_iterator end() const { return {&ranges_, ranges_.size()}; }
        [[nodiscard]] size_type size() const { return size_; }
        [[nodiscard]] bool empty() const { return size_ == 0; }
        // The number at the place; std::out_of_range if there is no such place
        [[nodiscard]] uint64_t operator[](size_type index) const;
        [[nodiscard]] uint64_t front() const { return (*this)[0]; }
        [[nodiscard]] uint64_t back() const { return (*this)[size_ - 1]; }
        [[nodiscard]] bool contains(uint64_t number) const;
        // The ranges first..last themselves (message_set::uids takes them as they are)
        [[nodiscard]] const std::vector<std::pair<uint64_t, uint64_t>>& ranges() const { return ranges_; }

        // ESEARCH: the tag of the command, MIN, MAX, COUNT as the server has given them
        [[nodiscard]] const std::optional<std::string>& tag() const { return tag_; }
        [[nodiscard]] bool is_uid() const { return uid_flag_; }
        [[nodiscard]] const std::optional<uint64_t>& min() const { return min_; }
        [[nodiscard]] const std::optional<uint64_t>& max() const { return max_; }
        [[nodiscard]] const std::optional<uint64_t>& count() const { return count_; }
        // PARTIAL (RFC 9394): the slices of the result set and the numbers in them; the numbers are also
        // in the ranges of the object
        [[nodiscard]] const std::vector<partial_slice>& partials() const { return partials_; }

        // {"FOUND": [2, 10, 11, 12], "TAG": "...", "UID": true, "MIN": 2, "MAX": 12, "COUNT": 3, "PARTIAL": [...]}
        [[nodiscard]] json::object as_json() const override;
    };

    inline uint64_t found::operator[](const size_type index) const {
        if (index >= size_) throw std::out_of_range("No such place in the found messages.");
        // the last range that starts at or before the place
        std::size_t low = 0, high = ranges_.size();
        while (high - low > 1) {
            const auto middle = (low + high) / 2;
            (before_[middle] <= index ? low : high) = middle;
        }
        return ranges_[low].first + (index - before_[low]);
    }

    inline bool found::contains(const uint64_t number) const {
        for (const auto& [first, last] : ranges_)
            if (number >= first && number <= last) return true;
        return false;
    }

    inline void found::add(const uint64_t first, const uint64_t last) {
        if (last < first) return;
        if (!ranges_.empty() && ranges_.back().second != UINT64_MAX && first == ranges_.back().second + 1)
            ranges_.back().second = last;       // the neighbour of the last range
        else {
            before_.push_back(size_);
            ranges_.emplace_back(first, last);
        }
        size_ += static_cast<std::size_t>(last - first + 1);
    }
}

#endif //ASHPRENGER_MAIL_OBJECT_FOUND_H
