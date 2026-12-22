// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The parser of a raw mail message (RFC 5322 + MIME) into mail::message.
//

#include <ashprenger/mail/message/message.h>
#include "string_utils.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mime.h"

namespace ashprenger::mail {
    namespace {
        using headers_t = std::vector<std::pair<std::string, std::string>>;

        std::string_view trim(std::string_view text) {
            while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
                text.remove_prefix(1);
            while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
                text.remove_suffix(1);
            return text;
        }

        std::optional<std::string> header_value(const headers_t& headers, const std::string_view name) {
            for (const auto& [key, value] : headers)
                if (key.size() == name.size()) {
                    bool same = true;
                    for (std::size_t i = 0; same && i < key.size(); ++i)
                        same = std::tolower(static_cast<unsigned char>(key[i])) == std::tolower(static_cast<unsigned char>(name[i]));
                    if (same) return value;
                }
            return std::nullopt;
        }

        void split_headers(std::string_view raw, headers_t& headers, std::string_view& body) {
            std::size_t sep = raw.find("\r\n\r\n");
            std::size_t sep_len = 4;
            if (sep == std::string_view::npos) {
                sep = raw.find("\n\n");
                sep_len = 2;
            }
            const auto head = sep == std::string_view::npos ? raw : raw.substr(0, sep);
            body = sep == std::string_view::npos ? std::string_view() : raw.substr(sep + sep_len);
            std::size_t pos = 0;
            while (pos < head.size()) {
                const auto end = head.find('\n', pos);
                const auto line_end = end == std::string_view::npos ? head.size() : end;
                auto line = head.substr(pos, line_end - pos);
                if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
                pos = end == std::string_view::npos ? head.size() : end + 1;
                if (line.empty()) continue;
                if ((line.front() == ' ' || line.front() == '\t') && !headers.empty()) {
                    headers.back().second.push_back(' ');
                    headers.back().second.append(trim(line));
                    continue;
                }
                const auto colon = line.find(':');
                if (colon == std::string_view::npos || colon == 0) continue;
                headers.emplace_back(std::string(trim(line.substr(0, colon))), std::string(trim(line.substr(colon + 1))));
            }
        }

        std::string unquote(std::string_view text) {
            text = trim(text);
            if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
                std::string result;
                for (std::size_t i = 1; i + 1 < text.size(); ++i) {
                    if (text[i] == '\\' && i + 2 < text.size()) ++i;
                    result.push_back(text[i]);
                }
                return result;
            }
            return std::string(text);
        }

        std::vector<std::string> split_semicolon(const std::string_view text) {
            std::vector<std::string> parts;
            std::string current;
            bool quoted = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (c == '"' && (i == 0 || text[i - 1] != '\\')) quoted = !quoted;
                if (c == ';' && !quoted) {
                    parts.push_back(std::move(current));
                    current.clear();
                } else
                    current.push_back(c);
            }
            parts.push_back(std::move(current));
            return parts;
        }

        struct type_info {
            std::string type {"text"}, subtype {"plain"};
            std::vector<std::pair<std::string, std::string>> params;
            [[nodiscard]] std::optional<std::string> param(const std::string_view name) const {
                return mime::parameter(params, name);
            }
        };

        type_info parse_type(const std::string_view value) {
            type_info result;
            const auto parts = split_semicolon(value);
            if (!parts.empty()) {
                const auto slash = parts.front().find('/');
                const auto type_text = trim(slash == std::string::npos ? std::string_view(parts.front()) : std::string_view(parts.front()).substr(0, slash));
                if (!type_text.empty()) result.type = internal::to_lower(type_text);
                if (slash != std::string::npos) {
                    const auto subtype_text = trim(std::string_view(parts.front()).substr(slash + 1));
                    if (!subtype_text.empty()) result.subtype = internal::to_lower(subtype_text);
                }
            }
            for (std::size_t i = 1; i < parts.size(); ++i) {
                const auto eq = parts[i].find('=');
                if (eq == std::string::npos) continue;
                auto name = internal::to_lower(trim(std::string_view(parts[i]).substr(0, eq)));
                auto val = unquote(std::string_view(parts[i]).substr(eq + 1));
                if (!name.empty()) result.params.emplace_back(std::move(name), std::move(val));
            }
            return result;
        }

        std::vector<address> parse_addresses(const std::string_view text) {
            std::vector<address> result;
            std::vector<std::string_view> items;
            std::size_t start = 0;
            int angle = 0;
            bool quoted = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (c == '"' && (i == 0 || text[i - 1] != '\\')) quoted = !quoted;
                else if (!quoted && c == '<') ++angle;
                else if (!quoted && c == '>' && angle > 0) --angle;
                else if (!quoted && angle == 0 && c == ',') {
                    items.push_back(text.substr(start, i - start));
                    start = i + 1;
                }
            }
            if (start <= text.size()) items.push_back(text.substr(start));
            for (const auto item : items) {
                auto part = trim(item);
                if (part.empty()) continue;
                std::string name, email;
                const auto left = part.find('<');
                const auto right = part.rfind('>');
                if (left != std::string_view::npos && right != std::string_view::npos && right > left) {
                    name = unquote(trim(part.substr(0, left)));
                    email = std::string(trim(part.substr(left + 1, right - left - 1)));
                } else
                    email = std::string(part);
                if (!name.empty()) name = mime::decode_header(name);
                // A comment in parentheses after the address: "user@example.com (Name)"
                if (const auto paren = email.find('('); paren != std::string::npos) {
                    if (name.empty()) name = mime::decode_header(std::string(trim(email.substr(paren + 1, email.rfind(')') == std::string::npos ? std::string::npos : email.rfind(')') - paren - 1))));
                    email = std::string(trim(email.substr(0, paren)));
                }
                if (!email.empty()) result.push_back({std::move(name), std::move(email)});
            }
            return result;
        }

        std::string decode_transfer(const std::string_view body, const std::string& encoding) {
            if (encoding == "base64") {
                const auto decoded = mime::base64_decode(body);
                return decoded ? *decoded : std::string(body);
            }
            if (encoding == "quoted-printable") return mime::qp_decode(body);
            return std::string(body);
        }

        struct boundary_line {
            std::size_t line_start {0};
            std::size_t next_start {0};
            bool closing {false};
        };

        std::optional<boundary_line> find_boundary(const std::string_view body, const std::size_t from, const std::string& delimiter) {
            std::size_t pos = from;
            while (pos < body.size()) {
                const auto end = body.find('\n', pos);
                const auto line_end = end == std::string_view::npos ? body.size() : end;
                auto line = body.substr(pos, line_end - pos);
                if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
                if (line.starts_with(delimiter)) {
                    auto rest = trim(line.substr(delimiter.size()));
                    if (rest.empty() || rest == "--" || rest.starts_with("--")) {
                        boundary_line result;
                        result.line_start = pos;
                        result.next_start = end == std::string_view::npos ? body.size() : end + 1;
                        result.closing = rest.starts_with("--");
                        return result;
                    }
                }
                if (end == std::string_view::npos) break;
                pos = end + 1;
            }
            return std::nullopt;
        }

        std::vector<std::string_view> split_multipart(const std::string_view body, const std::string& boundary) {
            std::vector<std::string_view> parts;
            const std::string delimiter = "--" + boundary;
            auto current = find_boundary(body, 0, delimiter);
            while (current && !current->closing) {
                const auto start = current->next_start;
                const auto next = find_boundary(body, start, delimiter);
                if (!next) {
                    parts.push_back(body.substr(start));
                    break;
                }
                auto end = next->line_start;
                if (end >= start + 2 && body[end - 2] == '\r' && body[end - 1] == '\n') end -= 2;
                else if (end > start && body[end - 1] == '\n') end -= 1;
                parts.push_back(body.substr(start, end - start));
                if (next->closing) break;
                current = next;
            }
            return parts;
        }

        struct parsed_part {
            std::string text, html;
            std::vector<attachment> files;
        };

        void parse_content(const std::string_view raw, parsed_part& out) {
            headers_t headers;
            std::string_view body;
            split_headers(raw, headers, body);
            const auto ct = parse_type(header_value(headers, "content-type").value_or("text/plain"));
            if (ct.type == "multipart") {
                const auto boundary = ct.param("boundary");
                if (boundary && !boundary->empty()) {
                    for (const auto part : split_multipart(body, *boundary)) parse_content(part, out);
                    return;
                }
            }
            const auto encoding = internal::to_lower(trim(header_value(headers, "content-transfer-encoding").value_or("")));
            auto decoded = decode_transfer(body, encoding);

            std::string disposition;
            std::vector<std::pair<std::string, std::string>> disposition_params;
            if (const auto value = header_value(headers, "content-disposition")) {
                const auto parts = split_semicolon(*value);
                if (!parts.empty()) disposition = internal::to_lower(trim(parts.front()));
                for (std::size_t i = 1; i < parts.size(); ++i) {
                    const auto eq = parts[i].find('=');
                    if (eq == std::string::npos) continue;
                    disposition_params.emplace_back(internal::to_lower(trim(std::string_view(parts[i]).substr(0, eq))), unquote(std::string_view(parts[i]).substr(eq + 1)));
                }
            }
            std::optional<std::string> filename = mime::parameter(disposition_params, "filename");
            if (!filename) filename = ct.param("name");
            std::string name;
            if (filename) name = mime::decode_header(*filename);

            std::string content_id(trim(header_value(headers, "content-id").value_or("")));
            if (content_id.size() >= 2 && content_id.front() == '<' && content_id.back() == '>')
                content_id = content_id.substr(1, content_id.size() - 2);

            const bool is_text = ct.type == "text" && (ct.subtype == "plain" || ct.subtype == "html");
            if (is_text && disposition != "attachment" && name.empty()) {
                std::string text = decoded;
                if (const auto charset = ct.param("charset"); charset && !charset->empty())
                    if (const auto converted = mime::to_utf8(decoded, *charset)) text = *converted;
                auto& target = ct.subtype == "html" ? out.html : out.text;
                if (!target.empty()) target.push_back('\n');
                target += text;
                return;
            }
            attachment file;
            file.filename = name;
            file.content_type = ct.type + "/" + ct.subtype;
            file.size = decoded.size();
            file.data = std::move(decoded);
            file.content_id = content_id;
            file.disposition = disposition;
            out.files.push_back(std::move(file));
        }

        bool standard_header(const std::string& name) {
            static constexpr std::string_view names[] = {
                "from", "to", "cc", "bcc", "reply-to", "subject", "date", "message-id", "in-reply-to",
                "mime-version", "content-type", "content-transfer-encoding", "content-disposition", "content-id",
                "content-description", "received", "return-path", "dkim-signature"
            };
            const auto lowered = internal::to_lower(name);
            for (const auto& item : names) if (item == lowered) return true;
            return false;
        }
    }

    std::optional<message> message::parse(const std::string_view raw) {
        if (raw.empty()) return std::nullopt;
        headers_t headers;
        std::string_view body;
        split_headers(raw, headers, body);

        message result;
        const auto first_address = [&](const std::string_view header) -> std::optional<address> {
            const auto value = header_value(headers, header);
            if (!value) return std::nullopt;
            const auto list = parse_addresses(*value);
            if (list.empty()) return std::nullopt;
            return list.front();
        };
        result.from_ = first_address("from");
        const auto fill = [&](const std::string_view header, std::vector<address>& target) {
            if (const auto value = header_value(headers, header)) target = parse_addresses(*value);
        };
        fill("to", result.to_);
        fill("cc", result.cc_);
        fill("bcc", result.bcc_);
        fill("reply-to", result.reply_to_);
        if (const auto subject = header_value(headers, "subject")) result.subject_ = mime::decode_header(*subject);
        if (const auto date = header_value(headers, "date")) result.date_ = *date;
        if (const auto id = header_value(headers, "message-id")) result.message_id_ = *id;
        if (const auto in_reply = header_value(headers, "in-reply-to")) result.in_reply_to_ = *in_reply;
        for (const auto& [name, value] : headers)
            if (!standard_header(name)) result.headers_.emplace_back(name, value);

        parsed_part part;
        parse_content(raw, part);
        result.text_ = std::move(part.text);
        result.html_ = std::move(part.html);
        result.attachments_ = std::move(part.files);
        return result;
    }
}
