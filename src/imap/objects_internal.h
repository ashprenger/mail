// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Internal helpers shared by the parts of the IMAP objects implementation (not installed).
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECTS_INTERNAL_H
#define ASHPRENGER_MAIL_IMAP_OBJECTS_INTERNAL_H

#include <charconv>
#include <cstdio>
#include <ranges>
#include <stdexcept>
#include <unordered_map>

#include <ashprenger/mail/imap/object_acl.h>
#include <ashprenger/mail/imap/object_capability.h>
#include <ashprenger/mail/imap/object_comparator.h>
#include <ashprenger/mail/imap/object_convert.h>
#include <ashprenger/mail/imap/object_enabled.h>
#include <ashprenger/mail/imap/object_flags.h>
#include <ashprenger/mail/imap/object_folder.h>
#include <ashprenger/mail/imap/object_folder_node.h>
#include <ashprenger/mail/imap/object_folder_status.h>
#include <ashprenger/mail/imap/object_found.h>
#include <ashprenger/mail/imap/object_id.h>
#include <ashprenger/mail/imap/object_language.h>
#include <ashprenger/mail/imap/object_list_rights.h>
#include <ashprenger/mail/imap/object_message.h>
#include <ashprenger/mail/imap/object_metadata.h>
#include <ashprenger/mail/imap/object_namespaces.h>
#include <ashprenger/mail/imap/object_quota.h>
#include <ashprenger/mail/imap/object_threads.h>
#include <ashprenger/mail/imap/object_uidplus.h>

#include "access.h"
#include "string_utils.h"
#include "keywords.h"
#include "lexis.h"
#include "mime.h"

namespace ashprenger::mail::imap::detail::objects_helpers {
        inline std::optional<flag::flag_t> system_flag(const std::string& name) {
            static constexpr std::pair<std::string_view, flag::flag_t> table[] = {
                {"\\Seen", flag::seen}, {"\\Answered", flag::answered}, {"\\Flagged", flag::flagged}, {"\\Deleted", flag::deleted},
                {"\\Draft", flag::draft}, {"\\Recent", flag::recent}, {"\\*", flag::new_allowed}};
            for (const auto& [text, value] : table)
                if (lexis::iequals(name, text)) return value;
            return std::nullopt;
        }

        // "2,10:12" -> 2, 10..12
        template <typename Add>
        inline void read_set(std::string_view set, const Add& add) {
            while (!set.empty()) {
                const auto comma = set.find(',');
                const auto part = set.substr(0, comma);
                set = comma == std::string_view::npos ? std::string_view() : set.substr(comma + 1);

                uint64_t first = 0, last = 0;
                const auto colon = part.find(':');
                const auto first_text = part.substr(0, colon);
                if (std::from_chars(first_text.data(), first_text.data() + first_text.size(), first).ec != std::errc()) continue;
                last = first;
                if (colon != std::string_view::npos) {
                    const auto last_text = part.substr(colon + 1);
                    if (std::from_chars(last_text.data(), last_text.data() + last_text.size(), last).ec != std::errc()) continue;
                }
                if (last < first) std::swap(first, last);
                add(first, last);
            }
        }

        inline std::vector<mail_address> convert_addresses(const std::vector<lexis::address>& addresses) {
            std::vector<mail_address> result;
            for (const auto& item : addresses) {
                if (!item.mailbox || !item.host) continue;      // the start or the end of a group of addresses
                result.push_back({item.name ? mime::decode_header(*item.name) : "", *item.mailbox + "@" + *item.host});
            }
            return result;
        }

        inline std::vector<std::pair<std::string, std::string>> pairs_of(const std::vector<lexis::body_parameter>& parameters) {
            std::vector<std::pair<std::string, std::string>> result;
            for (const auto& [name, value] : parameters) result.emplace_back(name, value);
            return result;
        }

        // A part that is not text, that has a name, or that is told to be an attachment is a file. The parts are
        // numbered as the protocol does.
        inline void collect_attachments(const lexis::body_part& part, const std::string& prefix, std::vector<attachment>& out) {
            if (!part.parts.empty()) {
                for (std::size_t i = 0; i < part.parts.size(); ++i)
                    collect_attachments(part.parts[i], prefix.empty() ? std::to_string(i + 1) : prefix + "." + std::to_string(i + 1), out);
                return;
            }

            // The name: filename of Content-Disposition, else name of Content-Type (RFC 2231, or encoded words)
            auto filename = mime::parameter(pairs_of(part.disposition_parameters), "filename");
            if (!filename) filename = mime::parameter(pairs_of(part.parameters), "name");
            const auto disposition = internal::to_lower(part.disposition.value_or(""));
            if (lexis::iequals(part.type, "TEXT") && !filename && disposition != "attachment") return;     // the text of the message

            std::string content_id = part.id.value_or("");
            if (content_id.size() >= 2 && content_id.front() == '<' && content_id.back() == '>')
                content_id = content_id.substr(1, content_id.size() - 2);
            out.push_back({prefix.empty() ? "1" : prefix, filename.value_or(""), internal::to_lower(part.type + "/" + part.subtype),
                part.size.value_or(0), disposition, std::move(content_id)});
        }

        inline thread_item convert_thread(const lexis::thread_node& node) {
            thread_item result{node.number, {}};
            result.replies.reserve(node.children.size());
            for (const auto& child : node.children)
                result.replies.push_back(convert_thread(child));
            return result;
        }

        // A builder that throws for a wrong response gives nullptr
        template <typename Make>
        auto or_null(Make make) -> decltype(make()) {
            try {
                return make();
            } catch (const std::exception&) {
                return nullptr;
            }
        }
        inline rights_t rights_from_text(const std::string& text) {
            rights_t result;
            for (const auto letter : text)
                if (const auto value = right_from_letter(letter)) result.insert(*value);
            return result;
        }

        inline std::string rights_to_text(const rights_t& rights) {
            std::string result;
            for (const auto value : {right::lookup, right::read, right::keep_seen, right::write, right::insert, right::post,
                right::create, right::delete_folder, right::delete_messages, right::expunge, right::administer, right::annotate})
                if (rights.contains(value)) result += right_letter(value);
            return result;
        }

        inline json::value thread_to_json(const thread_item& item) {
            json::object entry;
            if (item.number) entry["number"] = json::value(*item.number);
            if (!item.replies.empty())
                entry["replies"] = item.replies | std::views::transform(thread_to_json);
            return entry;
        }
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECTS_INTERNAL_H
