// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The text of a message for a server (shared internal, used by SMTP).
//

#ifndef ASHPRENGER_MAIL_MESSAGE_RENDER_H
#define ASHPRENGER_MAIL_MESSAGE_RENDER_H

#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace ashprenger::mail::detail {

    // What the server takes, the message is made for it
    struct render_options {
        bool eight_bit {false};     // 8BITMIME: a text with national characters goes as it is (8bit)
        bool utf8 {false};          // SMTPUTF8: the addresses with national characters go as they are
        // For the tests: the date of the message and the boundaries are fixed ("=_ashprenger_1", "=_ashprenger_2" ...)
        std::string date;
        bool fixed_boundaries {false};
    };

    // A piece of the text: the text itself, or a file that becomes Base64 lines (without the CRLF of the last line)
    struct segment {
        std::string text;
        std::string path;
        std::uintmax_t file_size {0};
    };

    struct rendered {
        std::vector<segment> segments;  // the header and the body with CRLF line ends, not yet prepared for sending
        std::uint64_t size {0};         // the size of the whole text
        std::string message_id;         // the Message-ID of the header
        bool eight_bit {false};         // a part is 8bit: MAIL FROM needs BODY=8BITMIME
        std::string problem;            // a file cannot be read or the transformation has failed; nothing is sent then
    };

    // The size of the Base64 lines of a file of `size` bytes without the CRLF of the last line
    std::uint64_t base64_lines_size(std::uintmax_t size);

    // Reads a rendered message in blocks
    class data_reader {
        const rendered& message_;
        std::size_t index_ {0};
        std::ifstream file_;
        std::uintmax_t left_ {0};
        bool in_file_ {false};

    public:
        explicit data_reader(const rendered& message) : message_(message) {}
        // The next block (of about `block` bytes or less) to `out`; false at the end. On an error `problem` is set
        // and false is returned.
        bool next(std::string& out, std::string& problem, std::size_t block = 256 * 1024);
    };

    // The whole text in memory; nullopt and the problem if a file cannot be read
    std::optional<std::string> whole_text(const rendered& message, std::string& problem);

    // The address for MAIL FROM / RCPT TO: the domain with national characters becomes Punycode. nullopt if the user
    // part has national characters and SMTPUTF8 cannot be used.
    std::optional<std::string> envelope_address(const std::string& email, bool utf8);
    // The address has national characters in the user part (they need SMTPUTF8)
    bool needs_utf8(const std::string& email);
}

#endif //ASHPRENGER_MAIL_MESSAGE_RENDER_H
