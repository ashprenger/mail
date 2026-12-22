// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The commands of the IMAP client (a group of commands).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    // STATUS "mailbox" (MESSAGES UIDNEXT ...)
    void command::status(const std::shared_ptr<connection> &conn, const folder_ref &folder,
        const std::vector<status_item> &items, const callback_t &callback) {
        if (items.empty()) return request::fail(callback, "No items of the status are asked.");
        if (std::ranges::find(items, status_item::highest_mod_seq) != items.end()
            && !require_capability(callback, capabilities_of(conn), "CONDSTORE")) return;
        if (std::ranges::find(items, status_item::mailbox_id) != items.end()
            && !require_capability(callback, capabilities_of(conn), "OBJECTID")) return;
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;

        std::vector<std::string> names;
        names.reserve(items.size());
        for (const auto item : items)
            names.emplace_back(status_item_name(item));
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted, "(" + lexis::concat(names) + ")"}),
            callback, std::string(const_str_status), object::t_folder_status);
    }

    void command::namespaces(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "NAMESPACE", true)) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), "", callback, std::string(const_str_namespace), object::t_namespaces);
    }

    namespace {
        bool select_checks(const callback_t& callback, const std::shared_ptr<connection>& conn, const select_parameters& params) {
            const auto caps = capabilities_of(conn);
            if (params.condstore && !require_capability(callback, caps, "CONDSTORE")) return false;
            if (params.annotate && !require_capability(callback, caps, "ANNOTATE-EXPERIMENT-1")) return false;
            if (params.qresync) {
                if (!require_capability(callback, caps, "QRESYNC")) return false;
                if (!require_capability(callback, caps, "CONDSTORE")) return false;
            }
            return true;
        }
    }

    // SELECT "folder" [(CONDSTORE ...)]: the answer builds the folder object, the connection registers it as the selected one
    void command::select(const std::shared_ptr<connection> &conn, const folder_ref &folder, const select_parameters &params, const callback_t &callback) {
        if (!select_checks(callback, conn, params)) return;
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;
        std::string modifiers, problem;
        if (!build_select_params(params, modifiers, problem)) return request::fail(callback, problem);
        request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted + modifiers, callback, std::string(const_str_select), object::t_folder,
            [](const std::shared_ptr<request>& self, const status::status_t result) {
                if (const auto conn = self->connection_.lock()) conn->folder_opened(self, result);
                return true;
            }, folder.name());
    }

    void command::select(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        select(conn, folder, {}, callback);
    }

    // EXAMINE "folder" [(CONDSTORE ...)]: the same as SELECT, but the folder is read-only
    void command::examine(const std::shared_ptr<connection> &conn, const folder_ref &folder, const select_parameters &params, const callback_t &callback) {
        if (!select_checks(callback, conn, params)) return;
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;
        std::string modifiers, problem;
        if (!build_select_params(params, modifiers, problem)) return request::fail(callback, problem);
        request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted + modifiers, callback, std::string(const_str_examine), object::t_folder,
            [](const std::shared_ptr<request>& self, const status::status_t result) {
                if (const auto conn = self->connection_.lock()) conn->folder_opened(self, result);
                return true;
            }, folder.name());
    }

    void command::examine(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        examine(conn, folder, {}, callback);
    }

    void command::create(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_create), std::nullopt);
    }

    // CREATE-SPECIAL-USE (RFC 6154): CREATE "folder" (USE (\Sent \Drafts))
    void command::create(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<purpose_t> &use, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "CREATE-SPECIAL-USE")) return;
        std::vector<std::string> names;
        for (const auto purpose : use) {
            const auto name = purpose_attribute_name(purpose);
            if (name.empty()) return request::fail(callback, "The purpose of the folder is wrong.");
            names.emplace_back(name);
        }
        if (names.empty()) return create(conn, folder, callback);
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn),
            lexis::concat({*quoted, "(USE (" + lexis::concat(names) + "))"}), callback, std::string(const_str_create), std::nullopt);
    }

    // CREATE "parent/name" (or "name" for the root)
    void command::create(const std::shared_ptr<connection> &conn, const folder_ref &parent, const std::string &name,
        const callback_t &callback) {
        if (name.empty()) return request::fail(callback, "The name of the folder is empty.");
        create(conn, parent.child(name), callback);
    }

    void command::remove(const std::shared_ptr<connection> &conn, const folder_ref &folder,
        const callback_t &callback) {
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_delete), std::nullopt);
    }

    void command::rename(const std::shared_ptr<connection> &conn, const folder_ref &folder, const folder_ref &new_name,
        const callback_t &callback) {
        const auto from = quote_folder(conn, folder, callback);
        if (!from) return;
        const auto to = quote_folder(conn, new_name, callback);
        if (!to) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*from, *to}), callback, std::string(const_str_rename), std::nullopt);
    }

    void command::subscribe(const std::shared_ptr<connection> &conn, const folder_ref &folder,
        const callback_t &callback) {
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_subscribe), std::nullopt);
    }

    void command::unsubscribe(const std::shared_ptr<connection> &conn, const folder_ref &folder,
        const callback_t &callback) {
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_unsubscribe), std::nullopt);
    }

    void command::list(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        list(conn,  folder, {} , {}, callback);
    }

    void command::list(const std::shared_ptr<connection> &conn, const folder_ref &folder, const list::options_t &opts,
        const callback_t &callback) {
        list(conn,  folder, opts , {}, callback);
    }

    // LIST [(selection options)] "" "pattern" [RETURN (return options)]
    void command::list(const std::shared_ptr<connection> &conn, const folder_ref &folder, const list::options_t &opts,
                       const list::returns_t &rets, const callback_t &callback) {
        list(conn, folder, opts, rets, {}, callback);
    }

    // LIST-STATUS (RFC 5819): RETURN (STATUS (items...))
    void command::list(const std::shared_ptr<connection> &conn, const folder_ref &folder, const list::options_t &opts,
                       const list::returns_t &rets, const std::vector<status_item> &status_items, const callback_t &callback) {
        list(conn, folder, opts, rets, status_items, {}, callback);
    }

    // LIST-EXTENDED (RFC 5258): also RETURN (METADATA (entries...))
    void command::list(const std::shared_ptr<connection> &conn, const folder_ref &folder, const list::options_t &opts,
                       const list::returns_t &rets, const std::vector<status_item> &status_items,
                       const std::vector<std::string> &metadata_entries, const callback_t &callback) {
        const auto caps = capabilities_of(conn);
        if (!opts.empty() || !rets.empty()) {
            if (!require_capability(callback, caps, "LIST-EXTENDED", true)) return;
        }
        for (const auto opt : opts) {
            if (opt == list::opt::special_use && !require_capability(callback, caps, "SPECIAL-USE", true)) return;
            if (opt == list::opt::recursive_match && !require_capability(callback, caps, "LIST-EXTENDED", true)) return;
        }
        for (const auto ret : rets) {
            if (ret == list::ret::children && !require_capability(callback, caps, "CHILDREN")) return;
            if (ret == list::ret::status && !require_capability(callback, caps, "LIST-STATUS")) return;
            if (ret == list::ret::special_use && !require_capability(callback, caps, "SPECIAL-USE", true)) return;
            if (ret == list::ret::my_rights && !require_capability(callback, caps, "ACL")) return;
            if (ret == list::ret::metadata && !require_capability(callback, caps, "METADATA")) return;
        }
        const auto pattern = quote_folder(conn, folder, callback);
        if (!pattern) return;
        bool ok = true;
        auto returns = list_return_options(rets, status_items, metadata_entries, ok);
        if (!ok) return request::fail(callback, returns);
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({
            lexis::options<list::opt::opt_t>(opts, list::opt::name),
            "\"\"", *pattern, returns
        }), callback, std::string(const_str_list), object::t_folder_node);
    }

    void command::lsub(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        if (const auto pattern = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({"\"\"", *pattern}), callback, std::string(const_str_lsub), object::t_folder_node);
    }

    void command::get_quota(const std::shared_ptr<connection> &conn, const folder_ref &root, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "QUOTA")) return;
        if (const auto quoted = request::quote_name(root.name(), callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_getquota), object::t_quota);
    }

    void command::get_quota_of_folder(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "QUOTA")) return;
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_getquotaroot), object::t_quota);
    }

    // SETQUOTA "root" (STORAGE 512 MESSAGE 100)
    void command::set_quota(const std::shared_ptr<connection> &conn, const folder_ref &root,
        const std::vector<std::pair<quota_kind, uint64_t>> &limits, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "QUOTA")) return;
        const auto quoted = request::quote_name(root.name(), callback);
        if (!quoted) return;
        std::vector<std::string> items;
        for (const auto& [kind, limit] : limits) {
            items.emplace_back(quota_kind_name(kind));
            items.push_back(std::to_string(limit));
        }
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted, "(" + lexis::concat(items) + ")"}), callback, std::string(const_str_setquota));
    }

    void command::get_acl(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ACL")) return;
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_getacl), object::t_acl);
    }

    void command::my_rights(const std::shared_ptr<connection> &conn, const folder_ref &folder, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ACL")) return;
        if (const auto quoted = quote_folder(conn, folder, callback))
            request::process_command<request_authenticated>(detail::access::session_of(conn), *quoted, callback, std::string(const_str_myrights), object::t_my_rights);
    }

    // SETACL "folder" "account" "+lrs"
    void command::set_acl(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::string &account,
        const store_mode mode, const rights_t &rights, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ACL")) return;
        const auto quoted_folder = quote_folder(conn, folder, callback);
        if (!quoted_folder) return;
        const auto quoted_account = request::quote_name(account, callback);
        if (!quoted_account) return;

        std::string letters = mode == store_mode::add ? "+" : mode == store_mode::remove ? "-" : "";
        for (const auto value : {right::lookup, right::read, right::keep_seen, right::write, right::insert, right::post,
            right::create, right::delete_folder, right::delete_messages, right::expunge, right::administer, right::annotate})
            if (rights.contains(value)) letters += right_letter(value);
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted_folder, *quoted_account, "\"" + letters + "\""}),
            callback, std::string(const_str_setacl));
    }

    void command::delete_acl(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::string &account, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ACL")) return;
        const auto quoted_folder = quote_folder(conn, folder, callback);
        if (!quoted_folder) return;
        const auto quoted_account = request::quote_name(account, callback);
        if (!quoted_account) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted_folder, *quoted_account}), callback, std::string(const_str_deleteacl));
    }

    // LISTRIGHTS "folder" "account"
    void command::listrights(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::string &account, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ACL")) return;
        const auto quoted_folder = quote_folder(conn, folder, callback);
        if (!quoted_folder) return;
        const auto quoted_account = request::quote_name(account, callback);
        if (!quoted_account) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted_folder, *quoted_account}),
            callback, std::string("LISTRIGHTS"), object::t_list_rights);
    }

    // COMPARATOR [(order...)] (RFC 5255, I18NLEVEL=2)
    void command::comparator(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        comparator(conn, {}, callback);
    }

    void command::comparator(const std::shared_ptr<connection> &conn, const std::vector<std::string> &orders, const callback_t &callback) {
        const auto caps = capabilities_of(conn);
        if (!has_capability(caps, "I18NLEVEL=2")) return request::fail_with(callback, errc::capability_missing, "The server does not support I18NLEVEL=2.");
        std::vector<std::string> args;
        for (const auto& order : orders) {
            const auto quoted = lexis::quote(order);
            if (!quoted) return request::fail(callback, "A comparator name is wrong.");
            args.push_back(*quoted);
        }
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat(args),
            callback, std::string("COMPARATOR"), object::t_comparator);
    }

    // GETMETADATA "folder" ("/private/comment" ...)
    void command::get_metadata(const std::shared_ptr<connection> &conn, const folder_ref &folder,
        const std::vector<std::string> &entries, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "METADATA")) return;
        if (entries.empty()) return request::fail(callback, "No entries are asked.");
        const auto quoted_folder = quote_folder(conn, folder, callback);
        if (!quoted_folder) return;
        std::vector<std::string> items;
        for (const auto& entry : entries) {
            const auto quoted = request::quote_name(entry, callback);
            if (!quoted) return;
            items.push_back(*quoted);
        }
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted_folder, "(" + lexis::concat(items) + ")"}),
            callback, std::string(const_str_getmetadata), object::t_metadata);
    }

    // SETMETADATA "folder" ("/private/comment" "value"); no value removes the entry
    void command::set_metadata(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::string &entry,
        const std::optional<std::string> &value, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "METADATA")) return;
        const auto quoted_folder = quote_folder(conn, folder, callback);
        if (!quoted_folder) return;
        const auto quoted_entry = request::quote_name(entry, callback);
        if (!quoted_entry) return;
        std::string quoted_value = "NIL";
        if (value) {
            const auto quoted = request::quote(*value, callback);
            if (!quoted) return;
            quoted_value = *quoted;
        }
        request::process_command<request_authenticated>(detail::access::session_of(conn), lexis::concat({*quoted_folder, "(" + *quoted_entry + " " + quoted_value + ")"}),
            callback, std::string(const_str_setmetadata));
    }
}
