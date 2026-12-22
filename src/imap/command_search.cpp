// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The commands of the IMAP client (a group of commands).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    // [UID] SEARCH criteria
    void command::search(const std::shared_ptr<objects::folder> &folder, const search_criteria &criteria,
        const callback_t &callback, const numbering by) {
        search_options options;
        options.criteria = criteria;
        options.by = by;
        search(folder, options, callback);
    }

    // [UID] SEARCH [CHARSET UTF-8] criteria [RETURN (...)]
    void command::search(const std::shared_ptr<objects::folder> &folder, const search_criteria &criteria,
        const search::returns_t &returns, const callback_t &callback, const numbering by,
        const std::optional<search::partial_range> &partial) {
        search_options options;
        options.criteria = criteria;
        options.returns = returns;
        options.by = by;
        options.partial = partial;
        search(folder, options, callback);
    }

    void command::search(const std::shared_ptr<objects::folder> &folder, const search_options &options, const callback_t &callback) {
        warn_if_sequence(options.by);
        const auto& criteria = options.criteria;
        const auto& returns = options.returns;
        const auto& partial = options.partial;
        if (!criteria.valid()) return request::fail(callback, "The criteria contain a text that cannot be sent.");
        const auto caps = capabilities_of(folder);
        if (criteria.requires_condstore() && !require_capability(callback, caps, "CONDSTORE")) return;
        if (criteria.requires_within() && !require_capability(callback, caps, "WITHIN")) return;
        if (criteria.requires_savedate() && !require_capability(callback, caps, "SAVEDATE")) return;
        for (const auto ret : returns) {
            if ((ret == search::ret::min || ret == search::ret::max || ret == search::ret::all || ret == search::ret::count)
                && !require_capability(callback, caps, "ESEARCH", true)) return;
            if (ret == search::ret::save && !require_capability(callback, caps, "SEARCHRES", true)) return;
            if (ret == search::ret::partial && !require_capability(callback, caps, "PARTIAL")) return;
            if ((ret == search::ret::context || ret == search::ret::update)
                && !require_capability(callback, caps, "CONTEXT=SEARCH")) return;
        }
        // A text that is not ASCII is searched for in UTF-8: an IMAP4rev1 server must be told the character set
        auto args = lexis::has_8bit(criteria.str()) ? "CHARSET UTF-8 " + criteria.str() : criteria.str();

        if (partial && (partial->first == 0 || partial->last < partial->first))
            return request::fail(callback, "The range of PARTIAL is empty or wrong.");
        bool has_partial = false;
        for (const auto ret : returns)
            if (ret == search::ret::partial) has_partial = true;
        if (partial && !has_partial) return request::fail(callback, "search::ret::partial is not in the returns.");
        if (has_partial && !partial) return request::fail(callback, "The range of PARTIAL is not given.");

        if (!returns.empty()) {
            std::string options_text;
            for (const auto ret : returns) {
                if (!options_text.empty()) options_text += ' ';
                options_text += search_return_name(ret);
                if (ret == search::ret::partial)
                    options_text += " " + std::to_string(partial->first) + ":" + std::to_string(partial->last);
            }
            // RFC 4731: RETURN comes before CHARSET / the criteria
            args = "RETURN (" + options_text + ") " + args;
        }

        request::process_command<request_selected>(folder, std::move(args), callback,
            std::string(options.by == numbering::uid ? const_str_uid_search : const_str_search), object::t_found,
            [](const std::shared_ptr<request>& self, const status::status_t result) {
                // A server may say nothing at all when nothing is found
                if (result == status::ok && !self->object_) self->object_ = detail::access::empty_found();
                return true;
            });
    }

    namespace {
        bool sort_keys(const std::vector<sort_by>& order, const caps_ptr& caps, const callback_t& callback, std::vector<std::string>& keys) {
            for (const auto& item : order) {
                if (item.descending) keys.emplace_back("REVERSE");
                if (item.key == sort_key::display || item.key == sort_key::display_to) {
                    if (!require_capability(callback, caps, "SORT=DISPLAY")) return false;
                    keys.emplace_back(item.key == sort_key::display ? "DISPLAYFROM" : "DISPLAYTO");
                } else if (item.key == sort_key::annotation) {
                    if (!require_capability(callback, caps, "ANNOTATE-EXPERIMENT-1")) return false;
                    if (item.annotation_entry.empty()
                        || (item.annotation_attribute != "value.priv" && item.annotation_attribute != "value.shared"))
                    {
                        request::fail_with(callback, errc::invalid_argument, "The annotation sort key needs an entry and value.priv or value.shared.");
                        return false;
                    }
                    const auto quoted = lexis::quote(item.annotation_entry);
                    if (!quoted) {
                        request::fail_with(callback, errc::invalid_argument, "The annotation entry is wrong.");
                        return false;
                    }
                    keys.emplace_back("ANNOTATION " + *quoted + " " + item.annotation_attribute);
                } else
                    keys.emplace_back(sort_key_name(item.key));
            }
            return true;
        }
    }

    // [UID] SORT (REVERSE DATE SUBJECT) UTF-8 criteria
    void command::sort(const std::shared_ptr<objects::folder> &folder, const std::vector<sort_by> &order,
        const search_criteria &criteria, const callback_t &callback, const numbering by) {
        sort_options options;
        options.order = order;
        options.criteria = criteria;
        options.by = by;
        sort(folder, options, callback);
    }

    // [UID] SORT [RETURN (...)] (keys) UTF-8 criteria (ESORT, RFC 5267)
    void command::sort(const std::shared_ptr<objects::folder> &folder, const std::vector<sort_by> &order,
        const search_criteria &criteria, const search::returns_t &returns, const callback_t &callback, const numbering by) {
        sort_options options;
        options.order = order;
        options.criteria = criteria;
        options.returns = returns;
        options.by = by;
        sort(folder, options, callback);
    }

    void command::sort(const std::shared_ptr<objects::folder> &folder, const sort_options &options, const callback_t &callback) {
        warn_if_sequence(options.by);
        const auto& order = options.order;
        const auto& criteria = options.criteria;
        const auto& returns = options.returns;
        const auto by = options.by;
        const auto caps = capabilities_of(folder);
        if (!require_capability(callback, caps, "SORT")) return;
        if (!returns.empty() && !require_capability(callback, caps, "ESORT")) return;
        if (order.empty()) return request::fail(callback, "No order is told.");
        if (!criteria.valid()) return request::fail(callback, "The criteria contain a text that cannot be sent.");
        for (const auto ret : returns)
            if (ret != search::ret::min && ret != search::ret::max && ret != search::ret::all && ret != search::ret::count)
                return request::fail(callback, "ESORT supports only MIN, MAX, ALL and COUNT.");

        std::vector<std::string> keys;
        if (!sort_keys(order, caps, callback, keys)) return;
        std::string name(const_str_sort);
        if (by == numbering::uid) name = "UID " + name;
        std::string prefix;
        if (!returns.empty()) {
            std::vector<std::string> names;
            for (const auto ret : returns) names.emplace_back(search_return_name(ret));
            prefix = "RETURN (" + lexis::concat(names) + ") ";
        }
        request::process_command<request_selected>(folder, lexis::concat({prefix + "(" + lexis::concat(keys) + ")", "UTF-8", criteria.str()}),
            callback, std::move(name), object::t_found);
    }

    // CANCELUPDATE "tag" (CONTEXT=SEARCH, RFC 5267)
    void command::cancelupdate(const std::shared_ptr<objects::folder> &folder, const std::string &tag, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(folder), "CONTEXT=SEARCH")) return;
        const auto quoted = request::quote(tag, callback);
        if (!quoted) return;
        request::process_command<request_selected>(folder, *quoted, callback, std::string("CANCELUPDATE"));
    }

    // [UID] THREAD REFERENCES UTF-8 criteria
    void command::thread(const std::shared_ptr<objects::folder> &folder, const thread_algorithm algorithm,
        const search_criteria &criteria, const callback_t &callback, const numbering by) {
        if (!require_capability(callback, capabilities_of(folder),
            algorithm == thread_algorithm::references ? "THREAD=REFERENCES" : "THREAD=ORDEREDSUBJECT")) return;
        if (!criteria.valid()) return request::fail(callback, "The criteria contain a text that cannot be sent.");
        warn_if_sequence(by);
        std::string name(const_str_thread);
        if (by == numbering::uid) name = "UID " + name;
        request::process_command<request_selected>(folder, lexis::concat({std::string(thread_algorithm_name(algorithm)), "UTF-8", criteria.str()}),
            callback, std::move(name), object::t_threads);
    }
}
