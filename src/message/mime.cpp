// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// MIME for both clients
//

#include "mime.h"
#include "string_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <map>

#if __has_include(<iconv.h>)
    #include <iconv.h>
    #define ASHPRENGER_MAIL_ICONV 1
#endif

namespace ashprenger::mail::mime {
    namespace {
        constexpr char base64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        constexpr char hex_digits[] = "0123456789ABCDEF";

        unsigned byte(const char c) { return static_cast<unsigned char>(c); }

        int hex_value(const char c) {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            return -1;
        }

        void append_utf8(std::string& out, const std::uint32_t code) {
            if (code < 0x80) out.push_back(static_cast<char>(code));
            else if (code < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            } else if (code < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (code >> 18)));
                out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
        }

        // Invalid sequences of UTF-8 become U+FFFD
        std::string clean_utf8(const std::string_view data) {
            std::string out;
            out.reserve(data.size());
            for (std::size_t i = 0; i < data.size();) {
                const unsigned c = byte(data[i]);
                std::size_t length = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
                bool valid = length != 0 && i + length <= data.size();
                for (std::size_t k = 1; valid && k < length; ++k) valid = (byte(data[i + k]) & 0xC0) == 0x80;
                if (valid) {
                    out.append(data.substr(i, length));
                    i += length;
                } else {
                    append_utf8(out, 0xFFFD);
                    ++i;
                }
            }
            return out;
        }

        std::string latin1(const std::string_view data) {
            std::string out;
            for (const char c : data) append_utf8(out, byte(c));
            return out;
        }

        // "?=" ends a word, the text may not have spaces
        std::optional<std::string> decode_word(const std::string_view charset, const char encoding, const std::string_view text) {
            std::optional<std::string> bytes;
            if (encoding == 'B' || encoding == 'b') bytes = base64_decode(text);
            else if (encoding == 'Q' || encoding == 'q') {
                std::string q(text);
                std::ranges::replace(q, '_', ' ');
                bytes = qp_decode(q);
            }
            if (!bytes) return std::nullopt;
            // RFC 2231 allows a language after the character set: "UTF-8*ru"
            return to_utf8(*bytes, charset.substr(0, charset.find('*')));
        }

        std::string percent_decode(const std::string_view text) {
            std::string out;
            for (std::size_t i = 0; i < text.size(); ++i) {
                if (text[i] == '%' && i + 2 < text.size() && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0) {
                    out.push_back(static_cast<char>(hex_value(text[i + 1]) * 16 + hex_value(text[i + 2])));
                    i += 2;
                } else
                    out.push_back(text[i]);
            }
            return out;
        }
    }

    // ------------------------------------------------------------------ Base64
    std::string base64_encode(const std::string_view data) {
        std::string result;
        result.reserve((data.size() + 2) / 3 * 4);
        std::size_t i = 0;
        for (; i + 2 < data.size(); i += 3) {
            const unsigned v = (byte(data[i]) << 16) | (byte(data[i + 1]) << 8) | byte(data[i + 2]);
            result.push_back(base64_table[v >> 18]);
            result.push_back(base64_table[(v >> 12) & 63]);
            result.push_back(base64_table[(v >> 6) & 63]);
            result.push_back(base64_table[v & 63]);
        }
        if (const auto rest = data.size() - i; rest == 1) {
            const unsigned v = byte(data[i]) << 16;
            result.push_back(base64_table[v >> 18]);
            result.push_back(base64_table[(v >> 12) & 63]);
            result.append("==");
        } else if (rest == 2) {
            const unsigned v = (byte(data[i]) << 16) | (byte(data[i + 1]) << 8);
            result.push_back(base64_table[v >> 18]);
            result.push_back(base64_table[(v >> 12) & 63]);
            result.push_back(base64_table[(v >> 6) & 63]);
            result.push_back('=');
        }
        return result;
    }

    std::string base64_lines(const std::string_view data) {
        const auto flat = base64_encode(data);
        std::string result;
        result.reserve(flat.size() + flat.size() / 76 * 2 + 2);
        for (std::size_t i = 0; i < flat.size(); i += 76)
            result.append(flat, i, 76).append("\r\n");
        return result;
    }

    std::optional<std::string> base64_decode(const std::string_view text) {
        std::string result;
        result.reserve(text.size() / 4 * 3);
        unsigned buffer = 0;
        int bits = 0;
        bool padding = false;
        for (const char c : text) {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            if (c == '=') {
                padding = true;
                continue;
            }
            if (padding) return std::nullopt;       // data after the padding
            const char* found = std::char_traits<char>::find(base64_table, 64, c);
            if (!found) return std::nullopt;
            buffer = (buffer << 6) | static_cast<unsigned>(found - base64_table);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                result.push_back(static_cast<char>((buffer >> bits) & 0xFF));
            }
        }
        return result;
    }

    // ------------------------------------------------------------------ Quoted-Printable
    std::string qp_encode(const std::string_view text) {
        std::string out;
        std::size_t column = 0;
        const auto put = [&](const std::string_view piece) {
            // A soft line break if the piece does not fit (the '=' takes the 76th place)
            if (column + piece.size() > 75) {
                out.append("=\r\n");
                column = 0;
            }
            out.append(piece);
            column += piece.size();
        };
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c == '\r' || c == '\n') {
                if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
                out.append("\r\n");
                column = 0;
                continue;
            }
            const bool line_end_next = i + 1 == text.size() || text[i + 1] == '\r' || text[i + 1] == '\n';
            const unsigned b = byte(c);
            // Spaces at the end of a line are lost on the way; '.' at the beginning of a line has a meaning for SMTP
            const bool literal = (b >= 33 && b <= 126 && c != '=' && !(c == '.' && column == 0))
                || ((c == ' ' || c == '\t') && !line_end_next);
            if (literal) put(std::string_view(&text[i], 1));
            else {
                const char encoded[3] = {'=', hex_digits[b >> 4], hex_digits[b & 15]};
                put(std::string_view(encoded, 3));
            }
        }
        return out;
    }

    std::string qp_decode(const std::string_view text) {
        std::string out;
        out.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '=') {
                out.push_back(text[i]);
                continue;
            }
            // A soft line break: '=' and spaces up to the end of the line
            std::size_t j = i + 1;
            while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) ++j;
            if (j < text.size() && (text[j] == '\r' || text[j] == '\n')) {
                if (text[j] == '\r' && j + 1 < text.size() && text[j + 1] == '\n') ++j;
                i = j;
                continue;
            }
            if (j == text.size()) {
                i = j;
                continue;
            }
            if (i + 2 < text.size() && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0) {
                out.push_back(static_cast<char>(hex_value(text[i + 1]) * 16 + hex_value(text[i + 2])));
                i += 2;
            } else
                out.push_back('=');
        }
        return out;
    }

    // ------------------------------------------------------------------ character sets
    std::optional<std::string> to_utf8(const std::string_view data, const std::string_view charset) {
        const auto name = internal::to_lower(charset);
        if (name.empty() || name == "utf-8" || name == "utf8") return clean_utf8(data);
        if (name == "us-ascii" || name == "ascii") return clean_utf8(data);
        if (name == "iso-8859-1" || name == "latin1" || name == "iso8859-1") return latin1(data);
#if defined(ASHPRENGER_MAIL_ICONV)
        const iconv_t converter = iconv_open("UTF-8", name.c_str());
        if (converter == reinterpret_cast<iconv_t>(-1)) return std::nullopt;
        std::string out;
        std::string input(data);
        char* in = input.data();
        std::size_t in_left = input.size();
        std::array<char, 4096> buffer {};
        while (in_left > 0) {
            char* out_ptr = buffer.data();
            std::size_t out_left = buffer.size();
            const auto result = iconv(converter, &in, &in_left, &out_ptr, &out_left);
            out.append(buffer.data(), buffer.size() - out_left);
            if (result == static_cast<std::size_t>(-1)) {
                if (errno == E2BIG) continue;
                // A byte that cannot be converted, or the text ends inside of a character
                append_utf8(out, 0xFFFD);
                ++in;
                --in_left;
                iconv(converter, nullptr, nullptr, nullptr, nullptr);
            }
        }
        iconv_close(converter);
        return out;
#else
        return std::nullopt;
#endif
    }

    // ------------------------------------------------------------------ headers
    std::string encode_words(const std::string_view utf8) {
        constexpr std::size_t chunk = 45;       // 45 bytes are 60 characters of Base64: the word is not longer than 75
        std::string result;
        for (std::size_t pos = 0; pos < utf8.size();) {
            std::size_t length = std::min(chunk, utf8.size() - pos);
            if (pos + length < utf8.size())
                while (length > 1 && (byte(utf8[pos + length]) & 0xC0) == 0x80) --length;
            if (!result.empty()) result.append("\r\n ");
            result.append("=?UTF-8?B?").append(base64_encode(utf8.substr(pos, length))).append("?=");
            pos += length;
        }
        return result;
    }

    std::string header_text(const std::string_view utf8) {
        const bool printable = std::ranges::all_of(utf8, [](const char c) { return byte(c) >= 0x20 && byte(c) < 0x7F; });
        return printable ? std::string(utf8) : encode_words(utf8);
    }

    std::string header_text(const std::string_view utf8, const bool eight_bit) {
        if (!eight_bit) return header_text(utf8);
        // The line ends and the control characters have no place in a header; the rest goes as it is
        const bool plain = std::ranges::all_of(utf8, [](const char c) {
            return byte(c) >= 0x20 && byte(c) != 0x7F;
        });
        return plain ? std::string(utf8) : header_text(utf8);
    }

    std::string decode_header(const std::string_view text) {
        std::string out;
        std::string pending_space;      // the spaces after an encoded word: dropped if the next one is encoded too
        bool after_word = false;
        std::size_t i = 0;
        while (i < text.size()) {
            if (text.substr(i, 2) == "=?") {
                // =?charset?E?text?=
                const auto q1 = text.find('?', i + 2);
                const auto q2 = q1 == std::string_view::npos ? q1 : text.find('?', q1 + 1);
                const auto end = q2 == std::string_view::npos ? q2 : text.find("?=", q2 + 1);
                if (end != std::string_view::npos && q2 == q1 + 2) {
                    const auto word = text.substr(q2 + 1, end - q2 - 1);
                    if (word.find(' ') == std::string_view::npos) {
                        if (const auto decoded = decode_word(text.substr(i + 2, q1 - i - 2), text[q1 + 1], word)) {
                            if (!after_word) out.append(pending_space);
                            pending_space.clear();
                            out.append(*decoded);
                            after_word = true;
                            i = end + 2;
                            continue;
                        }
                    }
                }
            }
            const char c = text[i++];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                if (c == ' ' || c == '\t') pending_space.push_back(c);
                continue;
            }
            out.append(pending_space);
            pending_space.clear();
            out.push_back(c);
            after_word = false;
        }
        out.append(pending_space);
        return clean_utf8(out);
    }

    std::optional<std::string> parameter(const std::vector<std::pair<std::string, std::string>>& parameters, const std::string_view name) {
        const auto wanted = internal::to_lower(name);
        std::optional<std::string> plain;
        std::optional<std::string> extended;
        std::map<int, std::pair<std::string, bool>> pieces;        // the number -> (the value, it is encoded)
        for (const auto& [key, value] : parameters) {
            const auto k = internal::to_lower(key);
            if (k == wanted) plain = value;
            else if (k == wanted + "*") extended = value;
            else if (k.starts_with(wanted + "*")) {
                auto rest = k.substr(wanted.size() + 1);
                const bool encoded = !rest.empty() && rest.back() == '*';
                if (encoded) rest.pop_back();
                if (rest.empty() || !std::ranges::all_of(rest, [](const char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }))
                    continue;
                pieces[std::stoi(rest)] = {value, encoded};
            }
        }

        // The encoded form: charset'language'percent-encoded bytes
        const auto decode_extended = [](const std::string_view value, const bool first, std::string& charset) {
            std::string_view data = value;
            if (first) {
                const auto a = value.find('\'');
                const auto b = a == std::string_view::npos ? a : value.find('\'', a + 1);
                if (b != std::string_view::npos) {
                    charset = std::string(value.substr(0, a));
                    data = value.substr(b + 1);
                }
            }
            return percent_decode(data);
        };

        if (extended) {
            std::string charset;
            const auto bytes = decode_extended(*extended, true, charset);
            return to_utf8(bytes, charset).value_or(bytes);
        }
        if (!pieces.empty()) {
            std::string charset;
            std::string bytes;
            for (const auto& [number, piece] : pieces)
                bytes += piece.second ? decode_extended(piece.first, number == pieces.begin()->first, charset) : piece.first;
            return to_utf8(bytes, charset).value_or(bytes);
        }
        if (plain) return decode_header(*plain);     // many programs put encoded words here
        return std::nullopt;
    }

    // ------------------------------------------------------------------ international domains
    namespace {
        // The code points of UTF-8; nullopt for a broken sequence
        std::optional<std::vector<char32_t>> code_points(const std::string_view text) {
            std::vector<char32_t> result;
            for (std::size_t i = 0; i < text.size();) {
                const unsigned b = byte(text[i]);
                const std::size_t length = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
                if (length == 0 || i + length > text.size()) return std::nullopt;
                char32_t point = length == 1 ? b : b & (0x7F >> length);
                for (std::size_t k = 1; k < length; ++k) {
                    if ((byte(text[i + k]) & 0xC0) != 0x80) return std::nullopt;
                    point = (point << 6) | (byte(text[i + k]) & 0x3F);
                }
                result.push_back(point);
                i += length;
            }
            return result;
        }

        // RFC 3492 with the parameters of IDNA
        std::string punycode(const std::vector<char32_t>& input) {
            constexpr char32_t base = 36, tmin = 1, tmax = 26, skew = 38, damp = 700;
            const auto digit = [](const char32_t d) { return static_cast<char>(d < 26 ? 'a' + d : '0' + (d - 26)); };
            const auto adapt = [&](char32_t delta, const char32_t points, const bool first) {
                delta = first ? delta / damp : delta / 2;
                delta += delta / points;
                char32_t k = 0;
                while (delta > ((base - tmin) * tmax) / 2) {
                    delta /= base - tmin;
                    k += base;
                }
                return k + (base - tmin + 1) * delta / (delta + skew);
            };

            std::string out;
            for (const auto c : input)
                if (c < 0x80) out.push_back(static_cast<char>(c));
            const auto basic = static_cast<char32_t>(out.size());
            char32_t handled = basic;
            if (basic > 0) out.push_back('-');

            char32_t n = 0x80, delta = 0, bias = 72;
            while (handled < input.size()) {
                char32_t m = 0x10FFFF;
                for (const auto c : input)
                    if (c >= n && c < m) m = c;
                delta += (m - n) * (handled + 1);
                n = m;
                for (const auto c : input) {
                    if (c < n) ++delta;
                    if (c != n) continue;
                    char32_t q = delta;
                    for (char32_t k = base;; k += base) {
                        const char32_t t = k <= bias ? tmin : k >= bias + tmax ? tmax : k - bias;
                        if (q < t) break;
                        out.push_back(digit(t + (q - t) % (base - t)));
                        q = (q - t) / (base - t);
                    }
                    out.push_back(digit(q));
                    bias = adapt(delta, handled + 1, handled == basic);
                    delta = 0;
                    ++handled;
                }
                ++delta;
                ++n;
            }
            return out;
        }
    }

    std::optional<std::string> idn_to_ascii(const std::string_view domain) {
        std::string result;
        std::size_t start = 0;
        while (start <= domain.size()) {
            auto end = domain.find('.', start);
            if (end == std::string_view::npos) end = domain.size();
            const auto label = domain.substr(start, end - start);
            auto points = code_points(label);
            if (!points) return std::nullopt;
            for (auto& c : *points)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (!result.empty() || start > 0) result.push_back('.');
            if (std::ranges::all_of(*points, [](const char32_t c) { return c < 0x80; }))
                for (const auto c : *points) result.push_back(static_cast<char>(c));
            else
                result.append("xn--").append(punycode(*points));
            start = end + 1;
        }
        return result;
    }
}
