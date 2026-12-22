// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The commands of the IMAP client (a group of commands).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    // ======================================================================
    // The commands of the selected state
    // ======================================================================
    void command::check(const std::shared_ptr<objects::folder> &folder, const callback_t &callback) {
        request::process_command<request_selected>(folder, "", callback, std::string(const_str_check));
    }

    void command::expunge(const std::shared_ptr<objects::folder> &folder, const callback_t &callback) {
        request::process_command<request_selected>(folder, "", callback, std::string(const_str_expunge));
    }

    // UID EXPUNGE set
    void command::expunge(const std::shared_ptr<objects::folder> &folder, const message_set &messages, const callback_t &callback) {
        if (!messages.valid() || messages.by() != numbering::uid) return request::fail(callback, "The messages must be told by UIDs.");
        if (!require_capability(callback, capabilities_of(folder), "UIDPLUS", true)) return;
        send_set(messages, callback, [folder](const message_set& part, const callback_t& cb) {
            request::process_command<request_selected>(folder, access::str(part), cb, "UID " + std::string(const_str_expunge));
        });
    }

    // STORE set +FLAGS.SILENT (\Seen keyword)
    void command::store(const std::shared_ptr<objects::folder> &folder, const message_set &messages, const store_mode mode,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords, const callback_t &callback) {
        store_options options;
        options.mode = mode;
        options.flags = flags;
        options.keywords = keywords;
        store(folder, messages, options, callback);
    }

    // STORE set (UNCHANGEDSINCE n) +FLAGS.SILENT (\Seen keyword)
    void command::store(const std::shared_ptr<objects::folder> &folder, const message_set &messages, const store_mode mode,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords,
        const std::optional<uint64_t> unchanged_since, const callback_t &callback) {
        store_options options;
        options.mode = mode;
        options.flags = flags;
        options.keywords = keywords;
        options.unchanged_since = unchanged_since;
        store(folder, messages, options, callback);
    }

    void command::store(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const store_options &options, const callback_t &callback) {
        warn_if_sequence(messages);
        const auto mode = options.mode;
        const auto& flags = options.flags;
        const auto& keywords = options.keywords;
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        if (flags.empty() && keywords.empty()) return request::fail(callback, "No flags to store.");
        if (options.unchanged_since && !require_capability(callback, capabilities_of(folder), "CONDSTORE")) return;

        std::vector<std::string> names;
        for (const auto flag : flags) {
            if (flag == flag::new_allowed) return request::fail(callback, "This flag cannot be stored.");
            names.emplace_back(flag_name(flag));
        }
        for (const auto& keyword : keywords) {
            if (!lexis::is_atom(keyword)) return request::fail(callback, "Invalid keyword.");
            names.push_back(keyword);
        }

        const std::string action = mode == store_mode::add ? "+FLAGS.SILENT" : mode == store_mode::remove ? "-FLAGS.SILENT" : "FLAGS.SILENT";
        const std::string modifier = options.unchanged_since
            ? " (UNCHANGEDSINCE " + std::to_string(*options.unchanged_since) + ")" : std::string();
        send_set(messages, callback, [folder, action, names, modifier](const message_set& part, const callback_t& cb) {
            request::process_command<request_selected>(folder, lexis::concat({access::str(part) + modifier, action, "(" + lexis::concat(names) + ")"}),
                cb, with_numbering(part, const_str_store));
        });
    }

    void command::copy(const std::shared_ptr<objects::folder> &folder, const message_set &messages, const folder_ref &destination, const callback_t &callback) {
        warn_if_sequence(messages);
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        if (const auto quoted = quote_folder(folder, destination, callback))
            send_set(messages, callback, [folder, name = *quoted](const message_set& part, const callback_t& cb) {
                request::process_command<request_selected>(folder, lexis::concat({access::str(part), name}), cb, with_numbering(part, const_str_copy), object::t_uidplus);
            });
    }

    void command::move(const std::shared_ptr<objects::folder> &folder, const message_set &messages, const folder_ref &destination, const callback_t &callback) {
        warn_if_sequence(messages);
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        if (!require_capability(callback, capabilities_of(folder), "MOVE", true)) return;
        if (const auto quoted = quote_folder(folder, destination, callback))
            send_set(messages, callback, [folder, name = *quoted](const message_set& part, const callback_t& cb) {
                request::process_command<request_selected>(folder, lexis::concat({access::str(part), name}), cb, with_numbering(part, const_str_move), object::t_uidplus);
            });
    }

    // FETCH set (UID FLAGS ENVELOPE ...)
    void command::fetch(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const std::vector<fetch_item> &items, const callback_t &callback) {
        fetch_options options;
        options.items = items;
        fetch(folder, messages, options, callback);
    }

    void command::fetch(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const std::vector<fetch_item> &items, const std::vector<fetch_section> &sections, const callback_t &callback) {
        fetch_options options;
        options.items = items;
        options.sections = sections;
        fetch(folder, messages, options, callback);
    }

    void command::fetch(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const std::vector<fetch_item> &items, const std::vector<fetch_section> &sections,
        const annotation_request &annotation, const callback_t &callback) {
        fetch_options options;
        options.items = items;
        options.sections = sections;
        options.annotation = annotation;
        fetch(folder, messages, options, callback);
    }

    void command::fetch(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const std::vector<fetch_item> &items, const std::vector<fetch_section> &sections,
        const annotation_request &annotation, const fetch_modifiers &modifiers, const callback_t &callback) {
        fetch_options options;
        options.items = items;
        options.sections = sections;
        options.annotation = annotation;
        options.modifiers = modifiers;
        fetch(folder, messages, options, callback);
    }

    void command::fetch(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const fetch_options &options, const callback_t &callback) {
        warn_if_sequence(messages);
        const auto& items = options.items;
        const auto& sections = options.sections;
        const auto& annotation = options.annotation;
        const auto& modifiers = options.modifiers;
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        const auto caps = capabilities_of(folder);
        if ((std::ranges::find(items, fetch_item::modseq) != items.end() || modifiers.changed_since)
            && !require_capability(callback, caps, "CONDSTORE"))
            return;
        if (std::ranges::find(items, fetch_item::savedate) != items.end() && !require_capability(callback, caps, "SAVEDATE"))
            return;
        if (std::ranges::find(items, fetch_item::emailid) != items.end() && !require_capability(callback, caps, "OBJECTID"))
            return;
        if (std::ranges::find(items, fetch_item::threadid) != items.end() && !require_capability(callback, caps, "OBJECTID"))
            return;
        if (std::ranges::find(items, fetch_item::preview) != items.end() && !require_capability(callback, caps, "PREVIEW"))
            return;
        if (std::ranges::find(items, fetch_item::snippet) != items.end()
            && !has_capability(caps, "SNIPPET") && !has_capability(caps, "SNIPPET=FUZZY"))
            return request::fail_with(callback, errc::capability_missing, "The server does not support SNIPPET.");
        for (const auto& section : sections)
            if (section.binary && !require_capability(callback, caps, "BINARY")) return;

        std::vector<std::string> names = {"UID"};   // the UID is needed to know the message whatever the numbering is
        if (items.empty())
            for (const auto item : {fetch_item::flags, fetch_item::envelope, fetch_item::size, fetch_item::internal_date, fetch_item::structure})
                names.emplace_back(fetch_item_name(item));
        else
            for (const auto item : items)
                names.emplace_back(fetch_item_name(item));
        for (const auto& section : sections) {
            std::string item, problem;
            if (!build_fetch_section(section, item, problem)) return request::fail(callback, problem);
            names.push_back(std::move(item));
        }
        if (!annotation.entries.empty() || !annotation.attributes.empty()) {
            if (!require_capability(callback, caps, "ANNOTATE-EXPERIMENT-1")) return;
            std::string item, problem;
            if (!build_annotation_query(annotation, item, problem)) return request::fail(callback, problem);
            names.push_back(std::move(item));
        }
        const std::string modifier = modifiers.changed_since
            ? " (CHANGEDSINCE " + std::to_string(*modifiers.changed_since) + ")" : std::string();
        send_set(messages, callback, [folder, names, modifier](const message_set& part, const callback_t& cb) {
            request::process_command<request_selected>(folder, lexis::concat({access::str(part), "(" + lexis::concat(names) + ")" + modifier}),
                cb, with_numbering(part, const_str_fetch), object::t_messages);
        });
    }

    void command::store_annotations(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const std::vector<annotation_entry> &entries, const callback_t &callback) {
        warn_if_sequence(messages);
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        if (!require_capability(callback, capabilities_of(folder), "ANNOTATE-EXPERIMENT-1")) return;
        std::string annotation, problem;
        if (!build_annotation_store(entries, annotation, problem)) return request::fail(callback, problem);
        send_set(messages, callback, [folder, annotation](const message_set& part, const callback_t& cb) {
            request::process_command<request_selected>(folder, lexis::concat({access::str(part), annotation}),
                cb, with_numbering(part, const_str_store));
        });
    }

    void command::conversions(const std::shared_ptr<connection> &conn, const std::string &source_type,
        const std::string &target_type, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "CONVERT")) return;
        const auto source = request::quote(source_type, callback);
        if (!source) return;
        const auto target = request::quote(target_type, callback);
        if (!target) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*source, *target}),
            callback, std::string("CONVERSIONS"), object::t_conversions);
    }

    void command::convert(const std::shared_ptr<objects::folder> &folder, const message_set &messages,
        const conversion_parameters &parameters, const std::vector<convert_item> &items, const callback_t &callback,
        const numbering by) {
        warn_if_sequence(messages);
        warn_if_sequence(by);
        if (!messages.valid()) return request::fail(callback, "The set of messages is empty or wrong.");
        if (items.empty()) return request::fail(callback, "No conversion items are given.");
        const auto caps = capabilities_of(folder);
        if (!require_capability(callback, caps, "CONVERT") || !require_capability(callback, caps, "BINARY")) return;
        std::string params, problem;
        if (!build_convert_params(parameters, params, problem)) return request::fail(callback, problem);
        std::vector<std::string> built;
        for (const auto& item : items) {
            std::string one;
            if (!build_convert_item(item, one, problem)) return request::fail(callback, problem);
            built.push_back(std::move(one));
        }
        const std::string list = built.size() == 1 ? built.front() : "(" + lexis::concat(built) + ")";
        const std::string name = std::string(by == numbering::uid ? "UID " : "") + "CONVERT";
        request::process_command<request_selected>(folder, lexis::concat({access::str(messages), params, list}),
            callback, name, object::t_converted);
    }
}
