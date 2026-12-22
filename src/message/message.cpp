// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Domain model of a mail message: builders, replies/forwards, helpers and MIME conversion entry points.
// MIME parsing/rendering live in parser.cpp, mime.cpp and render.h; this file contains the user-facing object.
//

#include <ashprenger/mail/message/message.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <ranges>
#include <string_view>
#include <openssl/evp.h>
#include "message_access.h"
#include "mime.h"
#include "render.h"

namespace ashprenger::mail {

    namespace {
        unsigned char byte(const char c) { return static_cast<unsigned char>(c); }

        // ---------------------------------------------------------------- checks
        bool has_line_break(const std::string& text) {
            return text.find_first_of("\r\n") != std::string::npos;
        }

        bool is_ascii(const std::string_view text) {
            return std::ranges::all_of(text, [](const char c) { return byte(c) < 0x80; });
        }

        bool printable_ascii(const std::string_view text) {
            return std::ranges::all_of(text, [](const char c) { return byte(c) >= 0x20 && byte(c) < 0x7F; });
        }

        bool valid_utf8(const std::string_view text) {
            for (std::size_t i = 0; i < text.size();) {
                const unsigned b = byte(text[i]);
                const std::size_t length = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
                if (length == 0 || i + length > text.size()) return false;
                for (std::size_t k = 1; k < length; ++k)
                    if ((byte(text[i + k]) & 0xC0) != 0x80) return false;
                i += length;
            }
            return true;
        }

        // The user part and the domain of an address: the last '@' divides them (a quoted user part may have '@')
        std::pair<std::string_view, std::string_view> split_address(const std::string_view email) {
            const auto at = email.rfind('@');
            if (at == std::string_view::npos) return {email, {}};
            return {email.substr(0, at), email.substr(at + 1)};
        }

        // RFC 5321 (Mailbox) with the national characters of RFC 6531: a dot-atom or a quoted string, '@', a domain
        // or an address literal in brackets
        bool valid_email(const std::string& email) {
            if (email.empty() || email.size() > 254 || !valid_utf8(email)) return false;
            const auto [local, domain] = split_address(email);
            if (local.empty() || domain.empty() || local.size() > 64) return false;

            if (local.front() == '"') {
                if (local.size() < 2 || local.back() != '"') return false;
                for (std::size_t i = 1; i + 1 < local.size(); ++i) {
                    const auto c = byte(local[i]);
                    if (c < 0x20 || c == 0x7F) return false;
                    if (c == '"') return false;
                    if (c == '\\' && ++i + 1 >= local.size()) return false;
                }
            } else {
                static constexpr std::string_view special = "!#$%&'*+-/=?^_`{|}~";
                if (local.front() == '.' || local.back() == '.' || local.find("..") != std::string_view::npos) return false;
                for (const char c : local)
                    if (!(byte(c) >= 0x80 || std::isalnum(byte(c)) || c == '.' || special.find(c) != std::string_view::npos)) return false;
            }

            if (domain.front() == '[')
                return domain.size() > 2 && domain.back() == ']' && is_ascii(domain)
                    && domain.substr(1, domain.size() - 2).find_first_of(" \\[]") == std::string_view::npos;
            if (domain.front() == '.' || domain.back() == '.' || domain.find("..") != std::string_view::npos) return false;
            for (const char c : domain)
                if (!(byte(c) >= 0x80 || std::isalnum(byte(c)) || c == '.' || c == '-')) return false;
            return true;
        }

        bool valid_header_name(const std::string& name) {
            if (name.empty()) return false;
            return std::ranges::all_of(name, [](const char c) { return byte(c) > 0x20 && byte(c) < 0x7F && c != ':'; });
        }

        // The headers that the library or the server makes itself. A header of the user with the same name would
        // duplicate them or contradict them: "Bcc" would show the hidden recipients to everybody, "Content-Type" would
        // break the MIME structure, "Return-Path" and "Received" belong to the servers on the way.
        bool reserved_header(const std::string& name) {
            static constexpr std::string_view reserved[] {
                "date", "from", "to", "cc", "bcc", "reply-to", "subject", "message-id", "mime-version", "content-type",
                "content-transfer-encoding", "content-disposition", "content-id", "x-priority", "importance",
                "disposition-notification-to", "return-path", "received", "dkim-signature"
            };
            std::string lower;
            lower.reserve(name.size());
            for (const char c : name) lower.push_back(static_cast<char>(std::tolower(byte(c))));
            for (const auto one : reserved)
                if (one == lower) return true;
            return false;
        }

        // ---------------------------------------------------------------- the header
        using mime::encode_words;
        using mime::header_text;

        // The address in the header: with SMTPUTF8 as it is, otherwise the domain in Punycode
        std::string header_email(const std::string& email, const bool utf8) {
            if (utf8 || is_ascii(email)) return email;
            return detail::envelope_address(email, false).value_or(email);
        }

        std::string format_address(const address& a, const bool utf8) {
            const auto email = header_email(a.email, utf8);
            if (a.name.empty()) return email;
            std::string name;
            if (printable_ascii(a.name)) {
                name = "\"";
                for (const char c : a.name) {
                    if (c == '"' || c == '\\') name.push_back('\\');
                    name.push_back(c);
                }
                name.push_back('"');
            } else
                name = encode_words(a.name);
            return name + " <" + email + ">";
        }

        std::string format_addresses(const std::vector<address>& list, const bool utf8) {
            std::string result;
            for (const auto& a : list) {
                if (!result.empty()) result.append(",\r\n ");
                result.append(format_address(a, utf8));
            }
            return result;
        }

        // RFC 5322 (2.2.3): a line of the header longer than 78 characters is folded before a space, if it has one
        std::string fold(const std::string& line) {
            std::string result;
            std::size_t start = 0;
            while (start < line.size()) {
                auto end = line.find("\r\n", start);
                if (end == std::string::npos) end = line.size();
                std::string_view rest(line.data() + start, end - start);
                while (rest.size() > 78) {
                    auto cut = rest.rfind(' ', 78);
                    if (cut == std::string_view::npos || cut == 0) cut = rest.find(' ', 79);
                    if (cut == std::string_view::npos) break;
                    result.append(rest.substr(0, cut)).append("\r\n");
                    rest.remove_prefix(cut);
                }
                result.append(rest);
                if (end < line.size()) result.append("\r\n");
                start = end + 2;
            }
            return result;
        }

        void add_header(std::string& out, const std::string& name, const std::string& value) {
            out.append(fold(name + ": " + value)).append("\r\n");
        }

        // ---------------------------------------------------------------- the date and the random strings
        std::string mail_date() {
            using namespace std::chrono;
            static constexpr std::array<const char*, 7> days {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
            static constexpr std::array<const char*, 12> months {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            const auto now = floor<seconds>(system_clock::now());
            const auto day = floor<std::chrono::days>(now);
            const year_month_day date {day};
            const hh_mm_ss time {now - day};
            char buffer[48];
            std::snprintf(buffer, sizeof(buffer), "%s, %02u %s %04d %02d:%02d:%02d +0000", days[weekday(day).c_encoding()],
                static_cast<unsigned>(date.day()), months[static_cast<unsigned>(date.month()) - 1], static_cast<int>(date.year()),
                static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()), static_cast<int>(time.seconds().count()));
            return buffer;
        }

        std::string random_hex(const std::size_t length) {
            static constexpr char digits[] = "0123456789abcdef";
            thread_local std::mt19937_64 engine {std::random_device {}()};
            std::string result;
            for (std::size_t i = 0; i < length; ++i)
                result.push_back(digits[engine() & 15]);
            return result;
        }

        // ---------------------------------------------------------------- MIME parts
        // A file is put into the body as a mark "\0<number>\0"; render() replaces the marks by the segments of the files
        struct part {
            std::string headers;    // lines with CRLF at the ends
            std::string body;       // without the last CRLF
        };

        struct builder {
            const detail::render_options& options;
            std::vector<const attachment*> files;
            unsigned boundaries {0};
            bool eight_bit {false};

            std::string boundary() {
                return "=_ashprenger_" + (options.fixed_boundaries ? std::to_string(++boundaries) : random_hex(24));
            }

            // CRLF at all the ends of lines
            static std::string normalize_lines(const std::string& text) {
                std::string result;
                result.reserve(text.size() + text.size() / 40);
                for (std::size_t i = 0; i < text.size(); ++i) {
                    if (text[i] == '\r') {
                        result.append("\r\n");
                        if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
                    } else if (text[i] == '\n')
                        result.append("\r\n");
                    else
                        result.push_back(text[i]);
                }
                return result;
            }

            // 7bit for ASCII; 8bit if the server takes it; else Quoted-Printable for a text that is mostly ASCII
            // (it stays readable and is smaller) and Base64 for the rest
            part text_part(const std::string& subtype, const std::string& text) {
                part result;
                result.headers = "Content-Type: text/" + subtype + "; charset=utf-8\r\n";
                const auto lines = normalize_lines(text);
                std::size_t line = 0, longest = 0, escaped = 0;
                bool ascii = true, zero = false;
                for (const char ch : lines) {
                    const auto c = byte(ch);
                    if (c >= 0x80) ascii = false;
                    if (c == 0) zero = true;
                    if (c >= 0x80 || c == '=' || (c < 0x20 && c != '\r' && c != '\n' && c != '\t')) ++escaped;
                    line = c == '\n' ? 0 : line + 1;
                    longest = std::max(longest, line);
                }
                const bool short_lines = longest <= 998 + 1;     // the CR is counted too
                if (!zero && short_lines && (ascii || (options.eight_bit && valid_utf8(lines)))) {
                    result.headers += ascii ? "Content-Transfer-Encoding: 7bit\r\n" : "Content-Transfer-Encoding: 8bit\r\n";
                    eight_bit = eight_bit || !ascii;
                    result.body = lines;
                } else if (escaped * 6 < lines.size()) {
                    result.headers += "Content-Transfer-Encoding: quoted-printable\r\n";
                    result.body = mime::qp_encode(lines);
                } else {
                    result.headers += "Content-Transfer-Encoding: base64\r\n";
                    result.body = mime::base64_lines(lines);
                    if (result.body.size() >= 2) result.body.resize(result.body.size() - 2);
                }
                return result;
            }

            // The name of a file: filename*= of RFC 2231 for national characters, and the encoded words in name= for
            // the old programs that know only them
            static std::string file_parameters(const std::string& parameter, const std::string& filename) {
                if (printable_ascii(filename)) {
                    std::string quoted;
                    for (const char c : filename) {
                        if (c == '"' || c == '\\') quoted.push_back('\\');
                        quoted.push_back(c);
                    }
                    return parameter + "=\"" + quoted + "\"";
                }
                if (parameter == "name") return "name=\"" + encode_words(filename) + "\"";
                static constexpr char digits[] = "0123456789ABCDEF";
                std::string encoded;
                for (const char ch : filename) {
                    const auto c = byte(ch);
                    if (std::isalnum(c) || c == '.' || c == '-' || c == '_') encoded.push_back(ch);
                    else encoded.append({'%', digits[c >> 4], digits[c & 15]});
                }
                return parameter + "*=utf-8''" + encoded;
            }

            part file_part(const attachment& file) {
                part result;
                auto type = file.content_type;
                // A text file is taken to be UTF-8 if its type does not tell the character set
                if (type.starts_with("text/") && type.find("charset") == std::string::npos) type += "; charset=utf-8";
                result.headers = "Content-Type: " + type + ";\r\n " + file_parameters("name", file.filename) + "\r\n"
                    + "Content-Transfer-Encoding: base64\r\n";
                if (!file.content_id.empty()) result.headers += "Content-ID: <" + file.content_id + ">\r\n";
                result.headers += std::string("Content-Disposition: ") + (file.content_id.empty() ? "attachment" : "inline") + ";\r\n "
                    + file_parameters("filename", file.filename) + "\r\n";
                if (!file.path.empty()) {
                    result.body = std::string(1, '\0') + std::to_string(files.size()) + std::string(1, '\0');
                    files.push_back(&file);
                } else {
                    result.body = mime::base64_lines(file.data);
                    if (result.body.size() >= 2) result.body.resize(result.body.size() - 2);
                }
                return result;
            }

            part multipart(const std::string& subtype, const std::vector<part>& parts) {
                const auto mark = boundary();
                part result;
                result.headers = "Content-Type: multipart/" + subtype + ";\r\n boundary=\"" + mark + "\"\r\n";
                for (const auto& p : parts)
                    result.body.append("--").append(mark).append("\r\n").append(p.headers).append("\r\n").append(p.body).append("\r\n");
                result.body.append("--").append(mark).append("--");
                return result;
            }
        };

        std::string guess_type(const std::string& filename) {
            static const std::vector<std::pair<std::string, std::string>> types {
                {"txt", "text/plain"}, {"html", "text/html"}, {"htm", "text/html"}, {"csv", "text/csv"}, {"json", "application/json"},
                {"xml", "application/xml"}, {"pdf", "application/pdf"}, {"zip", "application/zip"}, {"gz", "application/gzip"},
                {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"gif", "image/gif"}, {"svg", "image/svg+xml"},
                {"doc", "application/msword"}, {"docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document"},
                {"xls", "application/vnd.ms-excel"}, {"xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"},
                {"mp3", "audio/mpeg"}, {"mp4", "video/mp4"}
            };
            const auto dot = filename.rfind('.');
            if (dot == std::string::npos) return "application/octet-stream";
            auto extension = filename.substr(dot + 1);
            for (auto& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& [name, type] : types)
                if (name == extension) return type;
            return "application/octet-stream";
        }
    }

    // ------------------------------------------------------------------ the internal functions
    std::uint64_t detail::base64_lines_size(const std::uintmax_t size) {
        if (size == 0) return 0;
        const std::uint64_t characters = (size + 2) / 3 * 4;
        return characters + (characters + 75) / 76 * 2 - 2;
    }

    bool detail::data_reader::next(std::string& out, std::string& problem, const std::size_t block) {
        out.clear();
        while (out.size() < block) {
            if (in_file_) {
                // 57 bytes are one line of 76 characters: the blocks are made of whole lines
                const std::size_t want = static_cast<std::size_t>(std::min<std::uintmax_t>(left_, 57 * 1024));
                std::string data(want, '\0');
                file_.read(data.data(), static_cast<std::streamsize>(want));
                if (static_cast<std::size_t>(file_.gcount()) != want) {
                    problem = "The file \"" + message_.segments[index_].path + "\" has been changed or cannot be read.";
                    return false;
                }
                left_ -= want;
                auto lines = mime::base64_lines(data);
                if (left_ == 0) {
                    if (file_.peek() != std::char_traits<char>::eof()) {
                        problem = "The file \"" + message_.segments[index_].path + "\" has been changed.";
                        return false;
                    }
                    lines.resize(lines.size() - 2);
                    file_.close();
                    in_file_ = false;
                    ++index_;
                }
                out.append(lines);
                continue;
            }
            if (index_ == message_.segments.size()) break;
            const auto& piece = message_.segments[index_];
            if (piece.path.empty()) {
                out.append(piece.text);
                ++index_;
                continue;
            }
            file_.open(piece.path, std::ios::binary);
            if (!file_) {
                problem = "The file \"" + piece.path + "\" cannot be read.";
                return false;
            }
            left_ = piece.file_size;
            in_file_ = true;
            if (left_ == 0) {
                file_.close();
                in_file_ = false;
                ++index_;
            }
        }
        return !out.empty();
    }

    std::optional<std::string> detail::whole_text(const rendered& message, std::string& problem) {
        std::string result, block;
        result.reserve(static_cast<std::size_t>(message.size));
        data_reader reader(message);
        while (reader.next(block, problem)) result.append(block);
        if (!problem.empty()) return std::nullopt;
        return result;
    }

    bool detail::needs_utf8(const std::string& email) {
        return !is_ascii(split_address(email).first);
    }

    std::optional<std::string> detail::envelope_address(const std::string& email, const bool utf8) {
        if (is_ascii(email) || utf8) return email;
        const auto [local, domain] = split_address(email);
        if (!is_ascii(local)) return std::nullopt;
        const auto ascii_domain = mime::idn_to_ascii(domain);
        if (!ascii_domain) return std::nullopt;
        return std::string(local) + "@" + *ascii_domain;
    }

    // ------------------------------------------------------------------ the setters
    message& message::from(const std::string& email, const std::string& name) {
        from_ = address {name, email};
        return *this;
    }
    message& message::to(const std::string& email, const std::string& name) { to_.push_back({name, email}); return *this; }
    message& message::cc(const std::string& email, const std::string& name) { cc_.push_back({name, email}); return *this; }
    message& message::bcc(const std::string& email, const std::string& name) { bcc_.push_back({name, email}); return *this; }
    message& message::reply_to(const std::string& email, const std::string& name) { reply_to_.push_back({name, email}); return *this; }
    message& message::subject(const std::string& text) { subject_ = text; return *this; }
    message& message::text(const std::string& text) { text_ = text; return *this; }
    message& message::html(const std::string& html) { html_ = html; return *this; }
    message& message::priority(const mail::priority value) { priority_ = value; return *this; }
    message& message::message_id(const std::string& id) { message_id_ = id; return *this; }
    message& message::envelope_from(const std::string& email) { envelope_from_ = email; return *this; }
    message& message::delivery_status(const delivery_notification& request) { dsn_ = request; return *this; }

    message& message::request_delivery_report(const bool full_message) {
        delivery_notification request;
        request.notify = dsn::failure;
        request.full_message = full_message;
        return delivery_status(request);
    }
    message& message::read_receipt(const std::string& email) { read_receipt_ = email.empty() ? std::string(1, '\0') : email; return *this; }
    message& message::transform(transform_t hook) { transform_ = std::move(hook); return *this; }

    message& message::attach(const std::string& filename, const std::string& content_type, const std::string& data) {
        attachments_.push_back({filename, content_type, data, {}, 0, {}, {}});
        return *this;
    }

    message& message::attach(const std::string& filename, const std::string& data) {
        return attach(filename, guess_type(filename), data);
    }

    message& message::attach_inline(const std::string& content_id, const std::string& filename, const std::string& content_type, const std::string& data) {
        attachments_.push_back({filename, content_type, data, {}, 0, content_id, {}});
        return *this;
    }

    message& message::attach_inline(const std::string& content_id, const std::string& filename, const std::string& data) {
        return attach_inline(content_id, filename, guess_type(filename), data);
    }

    message& message::attach_file(const std::string& path) {
        return attach_inline_file({}, path);
    }

    message& message::attach_inline_file(const std::string& content_id, const std::string& path) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || !std::ifstream(path, std::ios::binary)) {
            problems_.push_back("The file \"" + path + "\" cannot be read.");
            return *this;
        }
        const auto slash = path.find_last_of("/\\");
        const auto name = slash == std::string::npos ? path : path.substr(slash + 1);
        attachments_.push_back({name, guess_type(name), {}, path, size, content_id, {}});
        return *this;
    }

    message& message::header(const std::string& name, const std::string& value) {
        // The headers of the library are not replaced by a header of the user: the setters set them, and a signature
        // over the ready text is made by transform()
        if (reserved_header(name))
            problems_.push_back("The header \"" + name + "\" is made by the library; use its setters (bcc(), message_id(), ...) or transform().");
        else
            headers_.emplace_back(name, value);
        return *this;
    }

    std::vector<address> message::recipients() const {
        std::vector<address> all = to_;
        all.insert(all.end(), cc_.begin(), cc_.end());
        all.insert(all.end(), bcc_.begin(), bcc_.end());
        return all;
    }

    // ------------------------------------------------------------------ the check
    std::string message::problem() const {
        if (!problems_.empty()) return problems_.front();
        if (!from_) return "The sender is not set.";
        if (recipients().empty()) return "There is no recipient.";

        const auto check = [](const std::string& role, const address& a) -> std::string {
            if (!valid_email(a.email)) return "The address of the " + role + " is wrong: \"" + a.email + "\".";
            if (has_line_break(a.name)) return "The name of the " + role + " has a line break.";
            return {};
        };
        if (auto text = check("sender", *from_); !text.empty()) return text;
        for (const auto& a : to_) if (auto text = check("recipient", a); !text.empty()) return text;
        for (const auto& a : cc_) if (auto text = check("recipient", a); !text.empty()) return text;
        for (const auto& a : bcc_) if (auto text = check("recipient", a); !text.empty()) return text;
        for (const auto& a : reply_to_) if (auto text = check("reply address", a); !text.empty()) return text;
        if (envelope_from_ && !envelope_from_->empty() && !valid_email(*envelope_from_))
            return "The address of the envelope is wrong: \"" + *envelope_from_ + "\".";
        if (!read_receipt_.empty() && read_receipt_ != std::string(1, '\0') && !valid_email(read_receipt_))
            return "The address for the read receipt is wrong: \"" + read_receipt_ + "\".";
        if (dsn_ && (!printable_ascii(dsn_->envelope_id) || dsn_->envelope_id.size() > 100))
            return "The envelope identifier of the delivery notifications must be printable ASCII of no more than 100 characters.";

        if (has_line_break(subject_)) return "The subject has a line break.";
        if (!printable_ascii(message_id_)) return "The identifier of the message is wrong.";
        for (const auto& [name, value] : headers_) {
            if (!valid_header_name(name)) return "The name of the header is wrong: \"" + name + "\".";
            if (has_line_break(value)) return "The header \"" + name + "\" has a line break.";
        }
        for (const auto& file : attachments_) {
            if (file.filename.empty() || has_line_break(file.filename)) return "The name of an attached file is wrong.";
            if (file.content_type.find('/') == std::string::npos || !printable_ascii(file.content_type) || file.content_type.find_first_of(" \";") != std::string::npos)
                return "The type of the file \"" + file.filename + "\" is wrong.";
            if (!file.content_id.empty() && (!printable_ascii(file.content_id) || file.content_id.find_first_of(" <>\"") != std::string::npos))
                return "The content identifier of the file \"" + file.filename + "\" is wrong.";
        }
        return {};
    }

    bool message::valid() const { return problem().empty(); }

    namespace {
        std::string email_key(const std::string& email) {
            std::string result;
            result.reserve(email.size());
            for (const char c : email) result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            return result;
        }

        bool subject_prefix(const std::string& subject, const std::initializer_list<std::string_view> prefixes) {
            std::string lower_subject;
            lower_subject.reserve(subject.size());
            for (const char c : subject) lower_subject.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            for (const auto prefix : prefixes)
                if (lower_subject.starts_with(prefix)) return true;
            return false;
        }

        std::string display_address(const address& a) {
            return a.name.empty() ? a.email : a.name + " <" + a.email + ">";
        }

        std::string quote_lines(const std::string& text) {
            std::string result;
            std::size_t pos = 0;
            while (pos < text.size()) {
                const auto end = text.find('\n', pos);
                auto line = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                result.append("> ").append(line).append("\n");
                if (end == std::string::npos) break;
                pos = end + 1;
            }
            return result;
        }
    }

    // Builds a reply: From = me, To = Reply-To/From, Cc = the other participants when all is true, Re: subject,
    // In-Reply-To/References and a quoted original body.
    message message::reply(const address& me, const bool all, const std::string& body) const {
        message result;
        result.from(me.email, me.name);

        std::vector<std::string> seen;
        const auto add = [&](std::vector<address>& target, const address& a) {
            const auto key = email_key(a.email);
            if (key == email_key(me.email)) return;
            if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
            seen.push_back(key);
            target.push_back(a);
        };
        const address* main = nullptr;
        if (!reply_to_.empty()) main = &reply_to_.front();
        else if (from_) main = &*from_;
        if (main) add(result.to_, *main);
        if (all) {
            if (from_) add(result.cc_, *from_);
            for (const auto& a : to_) add(result.cc_, a);
            for (const auto& a : cc_) add(result.cc_, a);
            for (std::size_t i = 1; i < reply_to_.size(); ++i) add(result.cc_, reply_to_[i]);
        }

        result.subject_ = subject_;
        if (!subject_prefix(result.subject_, {"re:"})) result.subject_ = "Re: " + result.subject_;

        if (!message_id_.empty()) {
            result.header("In-Reply-To", message_id_);
            std::string references = in_reply_to_;
            if (!references.empty()) references.push_back(' ');
            references += message_id_;
            result.header("References", references);
        }

        result.text_ = body;
        if (!text_.empty()) {
            if (!result.text_.empty()) result.text_.append("\n\n");
            std::string attribution;
            if (!date_.empty()) attribution = "On " + date_ + ", ";
            if (main) attribution += display_address(*main);
            if (!attribution.empty()) {
                attribution += attribution.ends_with(", ") ? "wrote:" : " wrote:";
                result.text_.append(attribution).append("\n");
            }
            result.text_ += quote_lines(text_);
        }
        if (!html_.empty()) result.html_ = "<blockquote>" + html_ + "</blockquote>";
        return result;
    }

    // Builds a forward: Fwd: subject, forwarded header block, quoted body and copied attachments.
    message message::forward(const address& me, const address& to, const std::string& note) const {
        message result;
        result.from(me.email, me.name);
        result.to(to.email, to.name);
        result.subject_ = subject_;
        if (!subject_prefix(result.subject_, {"fwd:", "fw:"})) result.subject_ = "Fwd: " + result.subject_;

        std::string block = "\n---------- Forwarded message ----------\n";
        if (from_) block += "From: " + display_address(*from_) + "\n";
        if (!date_.empty()) block += "Date: " + date_ + "\n";
        if (!subject_.empty()) block += "Subject: " + subject_ + "\n";
        if (!to_.empty()) {
            block += "To: ";
            for (std::size_t i = 0; i < to_.size(); ++i) {
                if (i) block += ", ";
                block += display_address(to_[i]);
            }
            block += "\n";
        }
        if (!cc_.empty()) {
            block += "Cc: ";
            for (std::size_t i = 0; i < cc_.size(); ++i) {
                if (i) block += ", ";
                block += display_address(cc_[i]);
            }
            block += "\n";
        }
        block += "\n";

        result.text_ = note;
        if (!result.text_.empty()) result.text_ += "\n";
        result.text_ += block;
        result.text_ += text_;

        if (!html_.empty()) {
            result.html_ = note.empty() ? std::string() : "<p>" + note + "</p>\n";
            result.html_ += "<blockquote>" + html_ + "</blockquote>";
        }

        for (const auto& file : attachments_) {
            attachment copy = file;
            if (!(!html_.empty() && file.is_inline() && !file.content_id.empty())) {
                copy.content_id.clear();
                copy.disposition.clear();
            }
            result.attachments_.push_back(std::move(copy));
        }
        return result;
    }

    message message::reply_all(const address& me, const std::string& body) const {
        return reply(me, true, body);
    }

    message message::resend(const address& to) const {
        message result = *this;
        // The original recipients move to the headers and do not take part in the envelope (the SMTP RCPT)
        const auto put = [&](const std::string& name, const std::vector<address>& list) {
            if (list.empty()) return;
            std::string value;
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (i) value += ", ";
                value += display_address(list[i]);
            }
            result.headers_.emplace_back(name, std::move(value));
        };
        put("To", result.to_);
        put("Cc", result.cc_);
        result.to_.clear();
        result.cc_.clear();
        result.bcc_.clear();
        result.bcc_.push_back(to);
        return result;
    }

    message message::auto_reply(const address& me, const std::string& body) const {
        message result = reply(me, false, body);
        result.header("Auto-Submitted", "auto-replied");
        result.subject_ = "Auto: " + result.subject_;
        return result;
    }

    message message::draft_copy() const { return *this; }

    // Renders the message as MIME text; empty when the message is not valid for sending.
    std::optional<std::string> message::to_raw() const {
        if (!problem().empty()) return std::nullopt;
        const auto rendered = detail::access::render(*this, {});
        std::string problem;
        return detail::whole_text(rendered, problem);
    }

    std::string message::serialize() const {
        if (const auto raw = to_raw()) return *raw;
        return {};
    }

    message& message::attach_message(const message& other, const std::string& filename) {
        auto raw = other.to_raw();
        if (!raw) {
            problems_.push_back("The message cannot be attached.");
            return *this;
        }
        attachment file;
        file.filename = filename;
        file.content_type = "message/rfc822";
        file.size = raw->size();
        file.data = std::move(*raw);
        file.disposition = "attachment";
        attachments_.push_back(std::move(file));
        return *this;
    }

    attachment message::as_attachment(const std::string& filename) const {
        attachment file;
        file.filename = filename;
        file.content_type = "message/rfc822";
        file.data = serialize();
        file.size = file.data.size();
        file.disposition = "attachment";
        return file;
    }

    message& message::strip_inline() {
        std::erase_if(attachments_, [](const attachment& file) { return file.is_inline(); });
        return *this;
    }

    namespace {
        std::string html_to_text(const std::string& html) {
            std::string result;
            bool in_tag = false;
            std::string tag;
            for (std::size_t i = 0; i < html.size(); ++i) {
                const char c = html[i];
                if (c == '<') {
                    in_tag = true;
                    tag.clear();
                    continue;
                }
                if (in_tag) {
                    if (c == '>') {
                        in_tag = false;
                        std::string lower_tag;
                        for (const char t : tag) lower_tag.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(t))));
                        if (lower_tag.starts_with("br") || lower_tag.starts_with("/p") || lower_tag.starts_with("/div")
                            || lower_tag.starts_with("/li") || lower_tag.starts_with("p ") || lower_tag == "p")
                            result += '\n';
                    } else
                        tag.push_back(c);
                    continue;
                }
                if (c == '&') {
                    const auto semi = html.find(';', i);
                    if (semi != std::string::npos && semi - i <= 10) {
                        const auto entity = html.substr(i + 1, semi - i - 1);
                        if (entity == "amp") { result.push_back('&'); i = semi; continue; }
                        if (entity == "lt") { result.push_back('<'); i = semi; continue; }
                        if (entity == "gt") { result.push_back('>'); i = semi; continue; }
                        if (entity == "quot") { result.push_back('"'); i = semi; continue; }
                        if (entity == "#39" || entity == "apos") { result.push_back('\''); i = semi; continue; }
                        if (entity == "nbsp") { result.push_back(' '); i = semi; continue; }
                        if (entity.starts_with("#x") || entity.starts_with("#X")) {
                            unsigned value = 0;
                            bool ok = !entity.empty();
                            for (std::size_t k = 2; k < entity.size() && ok; ++k) {
                                const char digit = entity[k];
                                if (digit >= '0' && digit <= '9') value = value * 16 + static_cast<unsigned>(digit - '0');
                                else if (digit >= 'a' && digit <= 'f') value = value * 16 + static_cast<unsigned>(digit - 'a' + 10);
                                else if (digit >= 'A' && digit <= 'F') value = value * 16 + static_cast<unsigned>(digit - 'A' + 10);
                                else ok = false;
                            }
                            if (ok && value < 0x80) { result.push_back(static_cast<char>(value)); i = semi; continue; }
                        } else if (entity.starts_with('#') && entity.size() > 1) {
                            unsigned value = 0;
                            bool ok = true;
                            for (std::size_t k = 1; k < entity.size() && ok; ++k) {
                                if (entity[k] >= '0' && entity[k] <= '9') value = value * 10 + static_cast<unsigned>(entity[k] - '0');
                                else ok = false;
                            }
                            if (ok && value < 0x80) { result.push_back(static_cast<char>(value)); i = semi; continue; }
                        }
                    }
                }
                result.push_back(c);
            }
            return result;
        }

        std::string collapse(const std::string& text, const bool single_line) {
            std::string result;
            bool space = false;
            for (const char c : text) {
                if (single_line && (c == '\n' || c == '\r' || c == '\t' || c == ' ')) {
                    space = !result.empty();
                    continue;
                }
                if (space) { result.push_back(' '); space = false; }
                result.push_back(c);
            }
            return result;
        }
    }

    // Presentation helpers: plain_text() falls back to HTML stripped of tags; preview() collapses whitespace and cuts
    // the result; text_or_html() returns whichever body exists.
    std::string message::plain_text() const {
        if (!text_.empty()) return text_;
        return html_to_text(html_);
    }

    std::string message::preview(const std::size_t length) const {
        auto flat = collapse(plain_text(), true);
        while (!flat.empty() && flat.front() == ' ') flat.erase(flat.begin());
        if (flat.size() <= length) return flat;
        if (length <= 3) return flat.substr(0, length);
        return flat.substr(0, length - 3) + "...";
    }

    const std::string& message::text_or_html() const {
        return text_.empty() ? html_ : text_;
    }

    message message::without_attachments() const {
        message result = *this;
        result.attachments_.clear();
        return result;
    }

    message message::text_only() const {
        message result = *this;
        result.attachments_.clear();
        result.html_.clear();
        return result;
    }

    message message::metadata_only() const {
        message result = *this;
        result.attachments_.clear();
        result.text_.clear();
        result.html_.clear();
        return result;
    }

    std::vector<std::string> message::parts_of_type(const std::string& content_type) const {
        std::string wanted;
        for (const char c : content_type) wanted.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        std::vector<std::string> result;
        for (const auto& file : attachments_) {
            std::string type;
            for (const char c : file.content_type) type.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            if (type == wanted) result.push_back(file.data);
        }
        return result;
    }

    std::vector<std::string> message::calendar_invites() const { return parts_of_type("text/calendar"); }
    std::vector<std::string> message::vcard_contacts() const { return parts_of_type("text/vcard"); }

    std::vector<std::string> message::save_attachments(const std::string& directory) const {
        std::vector<std::string> saved;
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        if (ec) return saved;
        const auto base = std::filesystem::path(directory);
        std::size_t index = 0;
        for (const auto& file : attachments_) {
            std::string name = file.filename;
            const auto slash = name.find_last_of("/\\");
            if (slash != std::string::npos) name = name.substr(slash + 1);
            if (name.empty()) name = "attachment-" + std::to_string(index++);
            for (char& c : name)
                if (c == '\0' || c == '/' || c == '\\' || c == ':') c = '_';
            auto path = base / name;
            for (int n = 1; std::filesystem::exists(path, ec) && n < 1000; ++n) {
                const auto dot = name.find_last_of('.');
                const auto stem = dot == std::string::npos ? name : name.substr(0, dot);
                const auto ext = dot == std::string::npos ? std::string() : name.substr(dot);
                path = base / (stem + "-" + std::to_string(n) + ext);
            }
            std::string data = file.data;
            if (data.empty() && !file.path.empty()) {
                std::ifstream input(file.path, std::ios::binary);
                if (!input) continue;
                data.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
            } else if (data.empty())
                continue;
            std::ofstream output(path, std::ios::binary);
            if (!output) continue;
            output.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!output) continue;
            saved.push_back(path.string());
        }
        return saved;
    }

    std::string message::compute_digest() const {
        const auto raw = to_raw();
        if (!raw) return {};
        std::array<unsigned char, EVP_MAX_MD_SIZE> out {};
        unsigned length = 0;
        EVP_Digest(raw->data(), raw->size(), out.data(), &length, EVP_sha256(), nullptr);
        static constexpr char digits[] = "0123456789abcdef";
        std::string result;
        result.reserve(static_cast<std::size_t>(length) * 2);
        for (unsigned i = 0; i < length; ++i) {
            result.push_back(digits[out[i] >> 4]);
            result.push_back(digits[out[i] & 15]);
        }
        return result;
    }

    message message::trim_quoted() const {
        message result = *this;
        std::string clean;
        std::size_t pos = 0;
        while (pos < result.text_.size()) {
            const auto end = result.text_.find('\n', pos);
            auto line = result.text_.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            auto trimmed = line;
            if (!trimmed.empty() && trimmed.back() == '\r') trimmed.pop_back();
            std::size_t first = 0;
            while (first < trimmed.size() && (trimmed[first] == ' ' || trimmed[first] == '\t')) ++first;
            if (first >= trimmed.size() || trimmed[first] != '>') clean += trimmed + (end == std::string::npos ? "" : "\n");
            if (end == std::string::npos) break;
            pos = end + 1;
        }
        result.text_ = std::move(clean);
        return result;
    }

    std::optional<address> message::reply_target() const {
        if (!reply_to_.empty()) return reply_to_.front();
        return from_;
    }

    std::vector<std::pair<std::string, std::string>> message::thread_headers() const {
        std::vector<std::pair<std::string, std::string>> result;
        if (message_id_.empty()) return result;
        result.emplace_back("In-Reply-To", message_id_);
        std::string references = in_reply_to_;
        if (!references.empty()) references.push_back(' ');
        references += message_id_;
        result.emplace_back("References", std::move(references));
        return result;
    }

    message& message::deduplicate_recipients() {
        std::vector<std::string> seen;
        const auto keep = [&seen](const address& a) {
            const auto key = email_key(a.email);
            if (std::find(seen.begin(), seen.end(), key) != seen.end()) return false;
            seen.push_back(key);
            return true;
        };
        std::erase_if(to_, [&](const address& a) { return !keep(a); });
        std::erase_if(cc_, [&](const address& a) { return !keep(a); });
        std::erase_if(bcc_, [&](const address& a) { return !keep(a); });
        return *this;
    }

    std::optional<std::string> message::header(const std::string& name) const {
        for (const auto& [key, value] : headers_)
            if (email_key(key) == email_key(name)) return value;
        return std::nullopt;
    }

    message& message::remove_header(const std::string& name) {
        const auto key = email_key(name);
        std::erase_if(headers_, [&](const auto& item) { return email_key(item.first) == key; });
        return *this;
    }

    message& message::merge_headers(const message& other) {
        for (const auto& item : other.headers_)
            if (!header(item.first)) headers_.push_back(item);
        return *this;
    }

    // ------------------------------------------------------------------ the text of the message
    std::string detail::access::new_message_id(const message& mail) {
        const auto email = header_email(mail.from_ ? mail.from_->email : "localhost", false);
        const auto domain = split_address(email).second;
        return "<" + random_hex(12) + "." + random_hex(12) + "@" + (domain.empty() ? std::string("localhost") : std::string(domain)) + ">";
    }

    detail::rendered detail::access::render(const message& mail, const render_options& options) {
        rendered result;
        result.message_id = mail.message_id_.empty() ? new_message_id(mail) : mail.message_id_;
        const bool utf8 = options.utf8;

        std::string out;
        add_header(out, "Date", !options.date.empty() ? options.date : !mail.date_.empty() ? mail.date_ : mail_date());
        add_header(out, "From", format_address(*mail.from_, utf8));
        if (!mail.to_.empty()) add_header(out, "To", format_addresses(mail.to_, utf8));
        if (!mail.cc_.empty()) add_header(out, "Cc", format_addresses(mail.cc_, utf8));
        if (!mail.reply_to_.empty()) add_header(out, "Reply-To", format_addresses(mail.reply_to_, utf8));
        add_header(out, "Subject", header_text(mail.subject_, options.eight_bit));
        add_header(out, "Message-ID", result.message_id);
        if (mail.priority_ == mail::priority::high) out.append("X-Priority: 1\r\nImportance: high\r\n");
        if (mail.priority_ == mail::priority::low) out.append("X-Priority: 5\r\nImportance: low\r\n");
        if (!mail.read_receipt_.empty())
            add_header(out, "Disposition-Notification-To", mail.read_receipt_ == std::string(1, '\0')
                ? format_address(*mail.from_, utf8) : header_email(mail.read_receipt_, utf8));
        for (const auto& [name, value] : mail.headers_)
            add_header(out, name, header_text(value, options.eight_bit));
        out.append("MIME-Version: 1.0\r\n");

        builder make {options, {}, 0, false};
        std::vector<part> inline_parts, files;
        for (const auto& file : mail.attachments_) {
            // A part inside the html; without html it is an attachment that the program of the reader may show
            if (!file.content_id.empty() && !mail.html_.empty()) inline_parts.push_back(make.file_part(file));
            else files.push_back(make.file_part(file));
        }

        part top;
        if (!mail.html_.empty()) {
            auto html = make.text_part("html", mail.html_);
            if (!inline_parts.empty()) {
                inline_parts.insert(inline_parts.begin(), html);
                html = make.multipart("related", inline_parts);
            }
            top = mail.text_.empty() ? html : make.multipart("alternative", {make.text_part("plain", mail.text_), html});
        } else
            top = make.text_part("plain", mail.text_);

        if (!files.empty()) {
            files.insert(files.begin(), top);
            top = make.multipart("mixed", files);
        }
        result.eight_bit = make.eight_bit;
        out.append(top.headers).append("\r\n").append(top.body).append("\r\n");

        // The marks of the files become segments
        std::size_t start = 0;
        for (auto mark = out.find('\0'); mark != std::string::npos; mark = out.find('\0', start)) {
            const auto end = out.find('\0', mark + 1);
            result.segments.push_back({out.substr(start, mark - start), {}, 0});
            const auto& file = *make.files[std::stoul(out.substr(mark + 1, end - mark - 1))];
            result.segments.push_back({{}, file.path, file.size});
            start = end + 1;
        }
        result.segments.push_back({out.substr(start), {}, 0});
        for (const auto& piece : result.segments)
            result.size += piece.path.empty() ? piece.text.size() : base64_lines_size(piece.file_size);

        if (mail.transform_) {
            auto text = whole_text(result, result.problem);
            if (!text) return result;
            try {
                text = mail.transform_(std::move(*text));
            } catch (const std::exception& error) {
                result.problem = std::string("The transformation of the message has failed: ") + error.what();
                return result;
            }
            if (!text->ends_with("\r\n")) text->append("\r\n");
            result.size = text->size();
            result.segments = {{std::move(*text), {}, 0}};
        }
        return result;
    }
}
