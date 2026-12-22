// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Internal helpers shared by the parts of the IMAP command builder (not installed).
//

#ifndef ASHPRENGER_MAIL_IMAP_COMMAND_INTERNAL_H
#define ASHPRENGER_MAIL_IMAP_COMMAND_INTERNAL_H

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ashprenger/mail/imap/command.h>
#include <ashprenger/mail/imap/object_folder.h>
#include <ashprenger/mail/imap/object_capability.h>
#include <ashprenger/mail/imap/object_found.h>
#include <ashprenger/mail/imap/object_uidplus.h>
#include <ashprenger/mail/imap/object_message.h>

#include "access.h"
#include "keywords.h"
#include "request.h"
#include "session.h"
#include "invoke.h"
#include "message_access.h"
#include "logger.h"

namespace ashprenger::mail::imap::detail::commands {
        using caps_ptr = std::shared_ptr<objects::capability>;

        inline bool is_rev2(const caps_ptr& caps) {
            return caps && (caps->standard() == "IMAP4rev2" || caps->has("IMAP4rev2"));
        }

        // The capability is supported by the server, or it is a part of IMAP4rev2 when in_rev2 is true.
        // An unknown capability (the server has not told it yet) does not refuse anything.
        inline bool has_capability(const caps_ptr& caps, const std::string& name, const bool in_rev2 = false) {
            if (!caps) return true;
            if (in_rev2 && is_rev2(caps)) return true;
            return caps->has(name);
        }

        inline bool require_capability(const callback_t& callback, const caps_ptr& caps, const std::string& name, const bool in_rev2 = false) {
            if (has_capability(caps, name, in_rev2)) return true;
            request::fail_with(callback, errc::capability_missing,
                "The server does not support " + name + ".");
            return false;
        }

        inline caps_ptr capabilities_of(const std::shared_ptr<connection>& conn) {
            const auto session = detail::access::session_of(conn);
            return session ? session->capability() : nullptr;
        }

        inline caps_ptr capabilities_of(const std::shared_ptr<objects::folder>& folder) {
            const auto session = folder ? detail::access::session_of(*folder) : nullptr;
            return session ? session->capability() : nullptr;
        }

        inline const char* auth_capability(const auth_method method) {
            switch (method) {
                case auth_method::plain: return "AUTH=PLAIN";
                case auth_method::login: return "AUTH=LOGIN";
                case auth_method::oauth: return "AUTH=XOAUTH2";
                case auth_method::oauthbearer: return "AUTH=OAUTHBEARER";
                case auth_method::scram_sha256: return "AUTH=SCRAM-SHA-256";
                case auth_method::scram_sha256_plus: return "AUTH=SCRAM-SHA-256-PLUS";
                case auth_method::cram_md5: return "AUTH=CRAM-MD5";
            }
            return "";
        }

        // (CONDSTORE ANNOTATE QRESYNC (uidvalidity modseq known-uids (seq-set uid-set)))
        inline bool build_select_params(const select_parameters& params, std::string& out, std::string& problem) {
            std::vector<std::string> parts;
            if (params.condstore) parts.emplace_back("CONDSTORE");
            if (params.annotate) parts.emplace_back("ANNOTATE");
            if (params.qresync) {
                const auto& q = *params.qresync;
                if (q.uid_validity == 0) {
                    problem = "QRESYNC needs a non-zero UIDVALIDITY.";
                    return false;
                }
                std::string qr = "QRESYNC (" + std::to_string(q.uid_validity) + " " + std::to_string(q.mod_seq);
                if (q.known_uids) {
                    if (!q.known_uids->valid()) {
                        problem = "The known UIDs of QRESYNC are wrong.";
                        return false;
                    }
                    qr += " " + access::str(*q.known_uids);
                    if (q.seq_match) {
                        if (!q.seq_match->first.valid() || !q.seq_match->second.valid()) {
                            problem = "The sequence match data of QRESYNC is wrong.";
                            return false;
                        }
                        qr += " (" + access::str(q.seq_match->first) + " " + access::str(q.seq_match->second) + ")";
                    }
                }
                qr += ')';
                parts.push_back(std::move(qr));
            }
            out = parts.empty() ? std::string() : " (" + lexis::concat(parts) + ")";
            return true;
        }

        inline std::string with_numbering(const message_set& messages, const std::string_view name) {
            return messages.by() == numbering::uid ? "UID " + std::string(name) : std::string(name);
        }

        // The longest set of messages in one command: the servers limit the line (Gmail to about 8 KB)
        constexpr std::size_t max_set_length = 4000;

        // "RETURN (CHILDREN SPECIAL-USE STATUS (MESSAGES UNSEEN) METADATA ("/private/comment"))"
        inline std::string list_return_options(const list::returns_t& rets, const std::vector<status_item>& status_items,
            const std::vector<std::string>& metadata_entries, bool& ok) {
            ok = true;
            std::string result;
            for (const auto ret : rets) {
                if (!result.empty()) result += ' ';
                if (ret == list::ret::status) {
                    if (status_items.empty()) {
                        ok = false;
                        return "No items of the status are asked.";
                    }
                    result += "STATUS (";
                    for (std::size_t i = 0; i < status_items.size(); ++i) {
                        if (i) result += ' ';
                        result += status_item_name(status_items[i]);
                    }
                    result += ')';
                } else if (ret == list::ret::metadata) {
                    if (metadata_entries.empty()) {
                        ok = false;
                        return "No entries of the metadata are asked.";
                    }
                    result += "METADATA (";
                    for (std::size_t i = 0; i < metadata_entries.size(); ++i) {
                        const auto quoted = lexis::quote(metadata_entries[i]);
                        if (!quoted) {
                            ok = false;
                            return "A metadata entry is wrong.";
                        }
                        if (i) result += ' ';
                        result += *quoted;
                    }
                    result += ')';
                } else
                    result += list::ret::name.at(ret);
            }
            if (!result.empty()) result = "RETURN (" + result + ")";
            return result;
        }

        inline const char* search_return_name(const search::ret::ret_t ret) {
            switch (ret) {
                case search::ret::min: return "MIN";
                case search::ret::max: return "MAX";
                case search::ret::all: return "ALL";
                case search::ret::count: return "COUNT";
                case search::ret::save: return "SAVE";
                case search::ret::partial: return "PARTIAL";
                case search::ret::context: return "CONTEXT";
                case search::ret::update: return "UPDATE";
            }
            return {};
        }

        inline std::string imap_date(const std::chrono::sys_seconds time) {
            using namespace std::chrono;
            static constexpr const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            const auto day = floor<days>(time);
            const year_month_day date {day};
            const hh_mm_ss tod {time - day};
            char buffer[48];
            std::snprintf(buffer, sizeof(buffer), "%02u-%s-%04d %02d:%02d:%02d +0000",
                static_cast<unsigned>(date.day()), months[static_cast<unsigned>(date.month()) - 1], static_cast<int>(date.year()),
                static_cast<int>(tod.hours().count()), static_cast<int>(tod.minutes().count()), static_cast<int>(tod.seconds().count()));
            return "\"" + std::string(buffer) + "\"";
        }

        inline bool valid_part_path(const std::string& part) {
            if (part.empty()) return true;
            std::size_t start = 0;
            while (start < part.size()) {
                const auto dot = part.find('.', start);
                const auto end = dot == std::string::npos ? part.size() : dot;
                if (end == start) return false;
                for (std::size_t i = start; i < end; ++i)
                    if (part[i] < '0' || part[i] > '9') return false;
                if (part[start] == '0') return false;
                if (dot == std::string::npos) break;
                start = dot + 1;
                if (start == part.size()) return false;
            }
            return true;
        }

        // BODY.PEEK[HEADER.FIELDS (...)], BODY[1.2]<0.1024>, BINARY.PEEK[1], BINARY.SIZE[1]
        inline bool build_fetch_section(const fetch_section& s, std::string& out, std::string& problem) {
            if (!valid_part_path(s.part)) {
                problem = "The part number of the section is wrong.";
                return false;
            }
            if (s.region == fetch_region::mime && s.part.empty()) {
                problem = "MIME needs a part number.";
                return false;
            }
            if ((s.region == fetch_region::header_fields || s.region == fetch_region::header_fields_not) && s.fields.empty()) {
                problem = "No header fields of the section are given.";
                return false;
            }
            if (s.origin.has_value() != s.count.has_value()) {
                problem = "The partial fetch needs both origin and count.";
                return false;
            }
            if (s.count && (*s.count == 0 || (s.origin && *s.count > UINT64_MAX - *s.origin))) {
                problem = "The range of the partial fetch is wrong.";
                return false;
            }
            if (s.binary && s.size_only && (s.origin || s.count)) {
                problem = "BINARY.SIZE cannot be partial.";
                return false;
            }

            std::string spec = s.part;
            const auto suffix = [&spec](const std::string_view text) {
                if (!spec.empty()) spec.push_back('.');
                spec += text;
            };
            switch (s.region) {
                case fetch_region::body: break;
                case fetch_region::header: suffix("HEADER"); break;
                case fetch_region::text: suffix("TEXT"); break;
                case fetch_region::mime: suffix("MIME"); break;
                case fetch_region::header_fields:
                case fetch_region::header_fields_not: {
                    suffix(s.region == fetch_region::header_fields ? "HEADER.FIELDS" : "HEADER.FIELDS.NOT");
                    spec += " (";
                    for (std::size_t i = 0; i < s.fields.size(); ++i) {
                        if (s.fields[i].empty() || s.fields[i].find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos) {
                            problem = "A name of a header field is wrong.";
                            return false;
                        }
                        const auto quoted = lexis::quote(s.fields[i]);
                        if (!quoted) {
                            problem = "A name of a header field is wrong.";
                            return false;
                        }
                        if (i) spec += ' ';
                        spec += *quoted;
                    }
                    spec += ')';
                    break;
                }
            }

            std::string partial;
            if (s.origin)
                partial = "<" + std::to_string(*s.origin) + "." + std::to_string(*s.count) + ">";
            if (s.binary) {
                if (s.size_only)
                    out = "BINARY.SIZE[" + spec + "]";
                else
                    out = std::string(s.peek ? "BINARY.PEEK[" : "BINARY[") + spec + "]" + partial;
            } else
                out = std::string(s.peek ? "BODY.PEEK[" : "BODY[") + spec + "]" + partial;
            return true;
        }

        inline bool build_annotation_store(const std::vector<annotation_entry>& entries, std::string& out, std::string& problem) {
            if (entries.empty()) {
                problem = "No annotation entries are given.";
                return false;
            }
            out = "ANNOTATION (";
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].name.empty() || entries[i].attributes.empty()) {
                    problem = "An annotation entry has no name or attributes.";
                    return false;
                }
                const auto entry = lexis::quote(entries[i].name);
                if (!entry) {
                    problem = "An annotation entry name is wrong.";
                    return false;
                }
                if (i) out.push_back(' ');
                out += *entry;
                out += " (";
                for (std::size_t k = 0; k < entries[i].attributes.size(); ++k) {
                    const auto& attribute = entries[i].attributes[k];
                    const auto name = lexis::quote(attribute.name);
                    if (!name) {
                        problem = "An annotation attribute name is wrong.";
                        return false;
                    }
                    std::string value = "NIL";
                    if (attribute.value) {
                        const auto quoted = lexis::quote(*attribute.value);
                        if (!quoted) {
                            problem = "An annotation value is wrong.";
                            return false;
                        }
                        value = *quoted;
                    }
                    if (k) out.push_back(' ');
                    out += *name;
                    out.push_back(' ');
                    out += value;
                }
                out += ')';
            }
            out += ')';
            return true;
        }

        inline bool build_annotation_query(const annotation_request& query, std::string& out, std::string& problem) {
            if (query.entries.empty() || query.attributes.empty()) {
                problem = "The ANNOTATION query needs entries and attributes.";
                return false;
            }
            const auto list = [](const std::vector<std::string>& items, std::string& target) {
                if (items.size() == 1) {
                    const auto quoted = lexis::quote(items.front());
                    if (!quoted) return false;
                    target = *quoted;
                    return true;
                }
                target = "(";
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const auto quoted = lexis::quote(items[i]);
                    if (!quoted) return false;
                    if (i) target.push_back(' ');
                    target += *quoted;
                }
                target += ')';
                return true;
            };
            std::string entries, attributes;
            if (!list(query.entries, entries) || !list(query.attributes, attributes)) {
                problem = "An ANNOTATION entry or attribute is wrong.";
                return false;
            }
            out = "ANNOTATION (" + entries + " " + attributes + ")";
            return true;
        }

        inline bool build_convert_params(const conversion_parameters& p, std::string& out, std::string& problem) {
            out = "(";
            if (p.default_conversion || p.target_type.empty()) out += "NIL";
            else {
                const auto quoted = lexis::quote(p.target_type);
                if (!quoted) {
                    problem = "The target media type of CONVERT is wrong.";
                    return false;
                }
                out += *quoted;
            }
            if (!p.parameters.empty()) {
                out += " (";
                for (std::size_t i = 0; i < p.parameters.size(); ++i) {
                    const auto name = lexis::quote(p.parameters[i].first);
                    const auto value = lexis::quote(p.parameters[i].second);
                    if (!name || !value) {
                        problem = "A conversion parameter is wrong.";
                        return false;
                    }
                    if (i) out.push_back(' ');
                    out += *name;
                    out.push_back(' ');
                    out += *value;
                }
                out += ')';
            }
            out += ')';
            return true;
        }

        inline bool build_convert_item(const convert_item& item, std::string& out, std::string& problem) {
            if (!valid_part_path(item.part)) {
                problem = "The part number of CONVERT is wrong.";
                return false;
            }
            if (item.kind == convert_item_kind::body_mime && item.part.empty()) {
                problem = "BODY[...MIME] needs a part number.";
                return false;
            }
            if (item.origin.has_value() != item.count.has_value()) {
                problem = "The partial conversion needs both origin and count.";
                return false;
            }
            if (item.count && (*item.count == 0 || (item.origin && *item.count > UINT64_MAX - *item.origin))) {
                problem = "The range of the partial conversion is wrong.";
                return false;
            }
            const std::string partial = item.origin
                ? "<" + std::to_string(*item.origin) + "." + std::to_string(*item.count) + ">" : std::string();
            switch (item.kind) {
                case convert_item_kind::binary: out = "BINARY[" + item.part + "]" + partial; break;
                case convert_item_kind::binary_size: out = "BINARY.SIZE[" + item.part + "]"; break;
                case convert_item_kind::bodypart_structure: out = "BODYPARTSTRUCTURE[" + item.part + "]"; break;
                case convert_item_kind::available_conversions: out = "AVAILABLECONVERSIONS[" + item.part + "]"; break;
                case convert_item_kind::body_header:
                    out = item.part.empty() ? "BODY[HEADER]" : "BODY[" + item.part + ".HEADER]";
                    break;
                case convert_item_kind::body_mime: out = "BODY[" + item.part + ".MIME]"; break;
            }
            return true;
        }

        inline std::string append_flags(const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords, bool& ok) {
            ok = true;
            std::vector<std::string> names;
            for (const auto item : flags) {
                if (item == flag::new_allowed) {
                    ok = false;
                    return {};
                }
                names.emplace_back(flag_name(item));
            }
            for (const auto& keyword : keywords) {
                if (!lexis::is_atom(keyword)) {
                    ok = false;
                    return {};
                }
                names.push_back(keyword);
            }
            return names.empty() ? std::string() : "(" + lexis::concat(names) + ")";
        }

        using send_part_t = std::function<void(const message_set&, const callback_t&)>;

        // A long set is sent in parts, one command after another; the next part goes after the answer to the
        // previous one, an error stops the rest. The callback gets one answer: the messages of all the parts.
        inline void send_in_parts(const std::shared_ptr<std::vector<message_set>>& parts, const std::size_t index, const callback_t& callback,
            const send_part_t& send, const std::shared_ptr<std::shared_ptr<object>>& merged) {
            send((*parts)[index], object_lambda_t([=](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                if (const auto list = std::dynamic_pointer_cast<messages>(obj)) {
                    if (const auto all = std::dynamic_pointer_cast<messages>(*merged)) all->insert(all->end(), list->begin(), list->end());
                    else if (!*merged) *merged = list;
                } else if (const auto result = std::dynamic_pointer_cast<uidplus>(obj)) {
                    if (const auto all = std::dynamic_pointer_cast<uidplus>(*merged)) access::merge_uidplus(*all, *result);
                    else if (!*merged) *merged = result;
                }
                if (ec || index + 1 == parts->size())
                    return internal::invoke<object>(callback, ec, message, *merged ? *merged : obj);
                send_in_parts(parts, index + 1, callback, send, merged);
            }));
        }

        inline void send_set(const message_set& messages, const callback_t& callback, const send_part_t& send) {
            auto parts = std::make_shared<std::vector<message_set>>(access::split(messages, max_set_length));
            if (parts->size() == 1) return send(parts->front(), callback);
            send_in_parts(parts, 0, callback, send, std::make_shared<std::shared_ptr<object>>());
        }

        // Quoting of a folder name in the encoding of the session (modified UTF-7 or UTF-8)
        inline std::optional<std::string> quote_folder(const std::shared_ptr<session>& session, const folder_ref& folder, const callback_t& callback) {
            return request::quote_folder(session, folder.name(), callback);
        }

        inline std::optional<std::string> quote_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback) {
            return quote_folder(detail::access::session_of(conn), folder, callback);
        }

        inline std::optional<std::string> quote_folder(const std::shared_ptr<objects::folder>& folder, const folder_ref& target, const callback_t& callback) {
            return quote_folder(folder ? detail::access::session_of(*folder) : nullptr, target, callback);
        }

    // Sequence numbers point to messages by their position: an EXPUNGE before the command is sent moves them.
    inline void warn_if_sequence(const numbering by) {
        if (by == numbering::sequence)
            internal::log(log_level::warning, "imap",
                "Sequence numbers are used; an EXPUNGE before the command is sent may make them point to another message. Use UIDs instead.");
    }

    inline void warn_if_sequence(const message_set& messages) {
        warn_if_sequence(messages.by());
    }
}

#endif //ASHPRENGER_MAIL_IMAP_COMMAND_INTERNAL_H
