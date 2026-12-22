// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_FOLDER_STATUS_H
#define ASHPRENGER_MAIL_OBJECT_FOLDER_STATUS_H

#include <concepts>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <ashprenger/containers/unordered_map.hpp>

#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // One value of STATUS: a number for the counters, or a string for MAILBOXID (OBJECTID)
    class status_value {
        std::variant<uint64_t, std::string> value_;

    public:
        status_value(const uint64_t value) : value_(value) {}
        status_value(std::string value) : value_(std::move(value)) {}

        [[nodiscard]] bool is_number() const { return std::holds_alternative<uint64_t>(value_); }
        [[nodiscard]] bool is_text() const { return std::holds_alternative<std::string>(value_); }
        [[nodiscard]] std::optional<uint64_t> number() const {
            if (const auto* number = std::get_if<uint64_t>(&value_)) return *number;
            return std::nullopt;
        }
        [[nodiscard]] std::optional<std::string> text() const {
            if (const auto* text = std::get_if<std::string>(&value_)) return *text;
            return std::nullopt;
        }
        // For the counters: the number, or 0 for a string value
        [[nodiscard]] operator uint64_t() const { return number().value_or(0); }

        friend bool operator==(const status_value& a, const status_value& b) { return a.value_ == b.value_; }
        template <std::integral T>
        friend bool operator==(const status_value& a, const T b) { return a.number() == static_cast<uint64_t>(b); }
        template <std::integral T>
        friend bool operator!=(const status_value& a, const T b) { return !(a == b); }
        template <std::integral T>
        friend bool operator==(const T a, const status_value& b) { return b == a; }
        template <std::integral T>
        friend bool operator!=(const T a, const status_value& b) { return !(b == a); }
        friend bool operator==(const status_value& a, const std::string& b) { return a.text() == b; }
        friend bool operator!=(const status_value& a, const std::string& b) { return a.text() != b; }
        friend bool operator==(const status_value& a, const std::string_view b) {
            const auto text = a.text();
            return text && *text == b;
        }
        friend bool operator!=(const status_value& a, const std::string_view b) { return !(a == b); }
    };

    // The numbers about a folder that have been asked by the STATUS command, e.g. how many messages it has.
    // The object is a container: the key is the item, the value is the number; MAILBOXID is returned by
    // value(status_item::mailbox_id) as a string status_value.
    class folder_status : public object, public unordered_map<status_item, uint64_t> {
        friend struct detail::access;

        std::string path_;
        std::optional<std::string> mailbox_id_;

        folder_status() : object(t_folder_status) {}

    public:
        // {"STATUS": {"mailbox": "INBOX", "messages": 5, "uidnext": 12, "mailboxid": "..."}}
        [[nodiscard]] json::object as_json() const override;

        // The name of the folder
        [[nodiscard]] std::string path() const;
        [[nodiscard]] operator std::string() const { return path_; }
        // The value the server has given for the item; empty if it was not asked or not supported.
        // For status_item::mailbox_id the value is the string identifier (status_value::text()).
        [[nodiscard]] std::optional<status_value> value(status_item item) const;
        // Named accessors for the usual counters
        [[nodiscard]] std::optional<uint64_t> messages() const;
        [[nodiscard]] std::optional<uint64_t> recent() const;
        [[nodiscard]] std::optional<uint64_t> unseen() const;
        [[nodiscard]] std::optional<uint64_t> uid_next() const;
        [[nodiscard]] std::optional<uint64_t> uid_validity() const;
        [[nodiscard]] std::optional<uint64_t> highest_mod_seq() const;
        [[nodiscard]] std::optional<uint64_t> append_limit() const;
        // The unique identifier of the folder (status_item::mailbox_id)
        [[nodiscard]] std::optional<std::string> mailbox_id() const;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_FOLDER_STATUS_H
