// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// CONVERT (RFC 5259): the available conversions and the converted parts.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_CONVERT_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_CONVERT_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <ashprenger/containers/vector.hpp>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // One CONVERSION response: the supported source -> target conversion and its parameters
    struct conversion_info {
        std::string source_type;
        std::string target_type;
        std::vector<std::string> parameters;
    };

    // The answer of the CONVERSIONS command
    class conversions : public object, public vector<conversion_info> {
        friend struct detail::access;

        conversions() : object(t_conversions) {}

    public:
        // {"CONVERSIONS": [{"source": "...", "target": "...", "parameters": [...]}]}
        [[nodiscard]] json::object as_json() const override;
    };

    // One converted data item of a CONVERTED response
    struct converted_value {
        std::string item;                       // "BINARY[2]", "BINARY.SIZE[2]", "AVAILABLECONVERSIONS[2]" ...
        std::optional<uint64_t> size;           // BINARY.SIZE
        std::optional<std::string> data;        // BINARY / BODY[...]
        std::vector<std::string> types;         // AVAILABLECONVERSIONS
        std::optional<std::string> error;       // ERROR phrase
    };

    // The converted data of one message
    struct converted_message {
        uint64_t number {0};
        std::optional<uint64_t> uid;
        std::vector<converted_value> values;
    };

    // The answer of CONVERT / UID CONVERT: one entry per message
    class converted : public object {
        friend struct detail::access;

        std::vector<converted_message> messages_;

        converted() : object(t_converted) {}

    public:
        [[nodiscard]] const std::vector<converted_message>& messages() const { return messages_; }
        // {"CONVERTED": [{"number": 2, "uid": 10, "values": [...]}]}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_CONVERT_H
