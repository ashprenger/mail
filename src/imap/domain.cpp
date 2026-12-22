// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Domain API: folders, messages, queries and actions built on top of the raw IMAP commands.
//

#include <ashprenger/mail/imap/domain.h>

#include <boost/asio/error.hpp>

#include <ashprenger/mail/imap/command.h>
#include <ashprenger/mail/imap/object_capability.h>
#include <ashprenger/mail/imap/object_metadata.h>

#include "access.h"
#include "invoke.h"
#include "session.h"

namespace ashprenger::mail::imap::domain {
    namespace {
        using caps_ptr = std::shared_ptr<objects::capability>;

        bool is_rev2(const caps_ptr& caps) {
            return caps && (caps->standard() == "IMAP4rev2" || caps->has("IMAP4rev2"));
        }

        bool supports(const caps_ptr& caps, const std::string& name, const bool in_rev2 = false) {
            if (!caps) return false;
            if (in_rev2 && is_rev2(caps)) return true;
            return caps->has(name);
        }

        caps_ptr caps_of(const std::shared_ptr<connection>& conn) {
            const auto session = ::ashprenger::mail::imap::detail::access::session_of(conn);
            return session ? session->capability() : nullptr;
        }

        caps_ptr caps_of(const std::shared_ptr<objects::folder>& folder) {
            if (!folder) return nullptr;
            const auto session = ::ashprenger::mail::imap::detail::access::session_of(*folder);
            return session ? session->capability() : nullptr;
        }

        search_result to_result(const std::shared_ptr<found>& found) {
            search_result result;
            if (!found) return result;
            for (const auto uid : *found) result.uids.push_back(uid);
            result.total = found->count() ? found->count() : std::optional<uint64_t>(result.uids.size());
            result.min = found->min();
            result.max = found->max();
            return result;
        }
    }

    std::optional<std::string> server_details::value(const std::string& field) const {
        const auto it = fields.find(field);
        return it == fields.end() ? std::nullopt : std::optional<std::string>(it->second);
    }

    bool message_info::has_flag(const flag::flag_t value) const {
        return std::ranges::find(flags, value) != flags.end();
    }

    bool message_info::has_keyword(const std::string& keyword) const {
        return std::ranges::find(keywords, keyword) != keywords.end();
    }

    std::string message_info::text() const {
        return content ? content->plain_text() : std::string();
    }

    namespace {
        folder_state to_folder_state(const folder_status& status) {
            folder_state result;
            result.path = status.path();
            auto number = [&status](const status_item item) -> std::optional<uint32_t> {
                const auto value = status.value(item);
                if (!value) return std::nullopt;
                const auto n = value->number();
                return n ? std::optional<uint32_t>(static_cast<uint32_t>(*n)) : std::nullopt;
            };
            result.messages = number(status_item::messages);
            result.recent = number(status_item::recent);
            result.unseen = number(status_item::unseen);
            result.uid_next = number(status_item::uid_next);
            result.uid_validity = number(status_item::uid_validity);
            if (const auto value = status.value(status_item::highest_mod_seq); value && value->number())
                result.highest_mod_seq = *value->number();
            result.mailbox_id = status.mailbox_id();
            return result;
        }

        message_info to_message_info(const imap::message& source) {
            message_info result;
            result.number = static_cast<uint32_t>(source.number());
            result.uid = source.uid().value_or(0);
            result.size = source.size();
            result.subject = source.subject();
            for (const auto& item : source.from()) result.from.push_back({item.name, item.email});
            for (const auto& item : source.to()) result.to.push_back({item.name, item.email});
            for (const auto& item : source.cc()) result.cc.push_back({item.name, item.email});
            for (const auto value : {flag::seen, flag::answered, flag::flagged, flag::deleted, flag::draft, flag::recent})
                if (source.has_flag(value)) result.flags.push_back(value);
            result.keywords.assign(source.keywords().begin(), source.keywords().end());
            for (const auto& file : source.attachments()) {
                mail::attachment item;
                item.filename = file.filename;
                item.content_type = file.type;
                item.size = file.size;
                item.content_id = file.content_id;
                item.disposition = file.disposition;
                result.attachments.push_back(std::move(item));
            }
            for (const auto& section : source.sections())
                if (section.data) result.parts.push_back(*section.data);
            result.content = source.content();
            return result;
        }

        std::vector<message_info> to_messages(const std::shared_ptr<object>& obj) {
            std::vector<message_info> result;
            if (const auto list = std::dynamic_pointer_cast<messages>(obj))
                for (const auto& item : *list)
                    if (item) result.push_back(to_message_info(*item));
            return result;
        }

        std::pair<right, permission> right_pair(const permission value) {
            switch (value) {
                case permission::lookup: return {right::lookup, value};
                case permission::read: return {right::read, value};
                case permission::keep_seen: return {right::keep_seen, value};
                case permission::write: return {right::write, value};
                case permission::insert: return {right::insert, value};
                case permission::post: return {right::post, value};
                case permission::create: return {right::create, value};
                case permission::delete_folder: return {right::delete_folder, value};
                case permission::delete_messages: return {right::delete_messages, value};
                case permission::expunge: return {right::expunge, value};
                case permission::administer: return {right::administer, value};
                case permission::annotate: return {right::annotate, value};
            }
            return {right::lookup, value};
        }

        rights_t to_rights(const std::initializer_list<permission> list) {
            rights_t result;
            for (const auto value : list) result.insert(right_pair(value).first);
            return result;
        }
    }

    std::shared_ptr<connection> create_connection(boost::asio::io_context& io, const std::string& host,
        const std::optional<uint16_t> port, const connection_options& options) {
        auto conn = connection::create(io, host, port, options.protection, options.verify_certificate, options.proxy);
        if (conn) conn->command_timeout(options.command_timeout);
        return conn;
    }

    void connect(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& secret,
        const status_lambda_t& callback) {
        if (!conn) {
            if (callback) callback(make_error_code(errc::not_connected), "The connection is empty.");
            return;
        }
        const auto done = [callback](const error_code& ec, const std::string& message) {
            if (callback) callback(ec, message);
        };
        const auto authenticate = std::make_shared<std::function<void()>>();
        const auto enable = std::make_shared<std::function<void()>>();

        *enable = [conn, callback, done]() {
            const auto caps = caps_of(conn);
            std::vector<std::string> extensions;
            if (caps && !is_rev2(caps)) {
                if (caps->has("UTF8=ACCEPT")) extensions.emplace_back("UTF8=ACCEPT");
                if (caps->has("QRESYNC")) extensions.emplace_back("QRESYNC");
            }
            if (extensions.empty()) {
                done({}, {});
                return;
            }
            command::enable(conn, extensions, status_lambda_t([done](const error_code& ec, const std::string& message) {
                done(ec, message);
            }));
        };

        *authenticate = [conn, user, secret, enable, done]() {
            const auto caps = caps_of(conn);
            const auto has_auth = [&caps](const char* mechanism) { return caps && caps->has(mechanism); };
            const auto after = [enable, done](const error_code& ec, const std::string& message) {
                if (ec) { done(ec, message); return; }
                (*enable)();
            };
            if (conn->tls_active() && has_auth("AUTH=SCRAM-SHA-256-PLUS"))
                command::authenticate(conn, auth_method::scram_sha256_plus, user, secret, status_lambda_t(after));
            else if (has_auth("AUTH=SCRAM-SHA-256"))
                command::authenticate(conn, auth_method::scram_sha256, user, secret, status_lambda_t(after));
            else if (has_auth("AUTH=CRAM-MD5"))
                command::authenticate(conn, auth_method::cram_md5, user, secret, status_lambda_t(after));
            else if (has_auth("AUTH=PLAIN"))
                command::authenticate(conn, auth_method::plain, user, secret, status_lambda_t(after));
            else if (has_auth("AUTH=LOGIN"))
                command::authenticate(conn, auth_method::login, user, secret, status_lambda_t(after));
            else
                command::login(conn, user, secret, status_lambda_t(after));
        };

        conn->async_connect([conn, authenticate, done](const error_code& ec, const std::string& message) {
            if (ec) { done(ec, message); return; }
            if (conn->protection() == security::starttls && !conn->tls_active()) {
                command::starttls(conn, status_lambda_t([authenticate, done](const error_code& tls_ec, const std::string& tls_message) {
                    if (tls_ec) { done(tls_ec, tls_message); return; }
                    (*authenticate)();
                }));
                return;
            }
            (*authenticate)();
        });
    }

    void open_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const bool read_only,
        const callback_t& callback) {
        if (!conn) {
            internal::invoke<object>(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
            return;
        }
        if (read_only) command::examine(conn, folder, callback);
        else command::select(conn, folder, callback);
    }

    void server_info(const std::shared_ptr<connection>& conn, server_info_callback_t callback) {
        server_info(conn, server_id{}, std::move(callback));
    }

    void server_info(const std::shared_ptr<connection>& conn, const server_id& client_id, server_info_callback_t callback) {
        std::vector<std::pair<id_field, std::string>> fields = {
            {id_field::name, client_id.name},
            {id_field::version, client_id.version},
            {id_field::vendor, client_id.vendor}
        };
        if (client_id.support_url) fields.emplace_back(id_field::support_url, *client_id.support_url);
        if (client_id.address) fields.emplace_back(id_field::address, *client_id.address);
        command::id(conn, fields, object_lambda_t([callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
            const auto info = std::dynamic_pointer_cast<id>(obj);
            server_details details;
            if (info) {
                for (const auto& item : *info) details.fields.emplace(item.first, item.second);
                details.name = info->value(id_field::name).value_or("");
                details.version = info->value(id_field::version).value_or("");
                details.vendor = info->value(id_field::vendor).value_or("");
                details.support_url = info->value(id_field::support_url);
                details.address = info->value(id_field::address);
            }
            callback(ec, message, details);
        }));
    }

    namespace {
        std::vector<status_item> status_items_for(const caps_ptr& caps) {
            std::vector<status_item> items = {
                status_item::messages, status_item::unseen, status_item::recent,
                status_item::uid_next, status_item::uid_validity};
            if (supports(caps, "CONDSTORE")) items.push_back(status_item::highest_mod_seq);
            if (supports(caps, "OBJECTID")) items.push_back(status_item::mailbox_id);
            if (caps && (caps->has("APPENDLIMIT") || caps->has("APPENDLIMIT=..."))) items.push_back(status_item::append_limit);
            return items;
        }
    }

    void create_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback) {
        command::create(conn, folder, callback);
    }
    void create_folder(const std::shared_ptr<connection>& conn, const folder_ref& parent, const std::string& name,
        const callback_t& callback) {
        command::create(conn, parent, name, callback);
    }
    void remove_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback) {
        command::remove(conn, folder, callback);
    }
    void rename_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const folder_ref& new_name,
        const callback_t& callback) {
        command::rename(conn, folder, new_name, callback);
    }
    void subscribe_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback) {
        command::subscribe(conn, folder, callback);
    }
    void unsubscribe_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback) {
        command::unsubscribe(conn, folder, callback);
    }

    void list_folders(const std::shared_ptr<connection>& conn, const folder_tree_options& options, const callback_t& callback) {
        const auto caps = caps_of(conn);
        list::options_t opts;
        list::returns_t rets;
        std::vector<status_item> status_items;
        std::vector<std::string> metadata_entries;

        if (options.subscribed_only) {
            if (!supports(caps, "LIST-EXTENDED", true)) {
                command::lsub(conn, "*", callback);
                return;
            }
            opts.push_back(list::opt::subscribed);
        }
        if (options.with_status && supports(caps, "LIST-STATUS")) {
            rets.push_back(list::ret::status);
            status_items = status_items_for(caps);
        }
        if (options.with_rights && supports(caps, "ACL")) rets.push_back(list::ret::my_rights);
        if (options.with_metadata && supports(caps, "METADATA")) {
            rets.push_back(list::ret::metadata);
            metadata_entries = options.metadata_entries;
            if (metadata_entries.empty()) metadata_entries.emplace_back("/private/comment");
        }
        if (opts.empty() && rets.empty()) {
            command::list(conn, "*", callback);
            return;
        }
        command::list(conn, "*", opts, rets, status_items, metadata_entries, callback);
    }

    void list_folders(const std::shared_ptr<connection>& conn, const callback_t& callback) {
        list_folders(conn, folder_tree_options{}, callback);
    }

    void list_children(const std::shared_ptr<connection>& conn, const std::shared_ptr<folder_node>& parent, const callback_t& callback) {
        std::string pattern = "%";
        if (parent && !parent->is_root() && !parent->name().empty()) {
            const char sep = parent->separator() != '\0' ? parent->separator() : conn->separator();
            pattern = parent->name();
            if (pattern.back() != sep) pattern.push_back(sep);
            pattern.push_back('%');
        }
        command::list(conn, pattern, callback);
    }

    void list_subscribed(const std::shared_ptr<connection>& conn, const callback_t& callback) {
        folder_tree_options options;
        options.subscribed_only = true;
        options.with_status = false;
        list_folders(conn, options, callback);
    }

    std::shared_ptr<folder_node> find_folder(const std::shared_ptr<folder_node>& root, const std::string_view name) {
        if (!root) return nullptr;
        for (const auto& child : *root) {
            if (child->name() == name) return child;
            if (auto found = find_folder(child, name)) return found;
        }
        return nullptr;
    }

    std::shared_ptr<folder_node> special_folder(const std::shared_ptr<folder_node>& root, const purpose_t purpose) {
        if (!root) return nullptr;
        for (const auto& child : *root) {
            if (child->purpose() == purpose) return child;
            if (auto found = special_folder(child, purpose)) return found;
        }
        return nullptr;
    }

    void refresh_status(const std::shared_ptr<connection>& conn, const folder_ref& folder, folder_state_callback_t callback) {
        command::status(conn, folder, status_items_for(caps_of(conn)), object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                const auto status = std::dynamic_pointer_cast<folder_status>(obj);
                if (ec || !status) {
                    if (callback) callback(ec, message, {});
                    return;
                }
                if (callback) callback(ec, message, to_folder_state(*status));
            }));
    }

    sync_state get_sync_state(const std::shared_ptr<objects::folder>& folder) {
        if (!folder) return {};
        sync_state state;
        state.uid_validity = folder->uid_validity();
        state.mod_seq = folder->highest_mod_seq();
        state.uid_next = folder->uid_next();
        return state;
    }

    void sync(const std::shared_ptr<connection>& conn, const std::shared_ptr<objects::folder>& folder,
        const sync_state& since, sync_callback_t callback) {
        if (!conn || !folder) {
            if (callback) callback(make_error_code(errc::invalid_argument), "The connection or the folder is empty.", {});
            return;
        }
        const auto caps = caps_of(conn);
        if (!supports(caps, "CONDSTORE")) {
            if (callback) callback(make_error_code(errc::capability_missing), "The server does not support CONDSTORE.", {});
            return;
        }
        const auto finish = [callback, since, folder](const error_code& ec, const std::string& message,
            const std::shared_ptr<objects::folder>& refreshed, const std::vector<std::pair<uint64_t, uint64_t>>& vanished) {
            if (ec) {
                if (callback) callback(ec, message, {});
                return;
            }
            const auto changed = std::make_shared<sync_result>();
            changed->removed = vanished;
            if (refreshed) changed->highest_mod_seq = refreshed->highest_mod_seq();
            search_query query;
            query.criteria = search_criteria::modseq(since.mod_seq);
            search(folder, query, [callback, since, changed](const error_code& ec2, const std::string& message2, const search_result& result) {
                if (ec2) { if (callback) callback(ec2, message2, *changed); return; }
                const std::unordered_set<uint64_t> known(since.known_uids.begin(), since.known_uids.end());
                for (const auto uid : result.uids) {
                    if (!since.known_uids.empty() && known.contains(uid)) changed->changed_uids.push_back(uid);
                    else changed->new_uids.push_back(uid);
                }
                if (callback) callback({}, message2, *changed);
            });
        };

        if (supports(caps, "QRESYNC")) {
            select_parameters params;
            params.condstore = true;
            params.qresync.emplace();
            params.qresync->uid_validity = since.uid_validity;
            params.qresync->mod_seq = since.mod_seq;
            if (!since.known_uids.empty()) params.qresync->known_uids = message_set::uids(since.known_uids);
            command::select(conn, folder->path(), params, object_lambda_t(
                [finish](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                    const auto refreshed = std::dynamic_pointer_cast<objects::folder>(obj);
                    finish(ec, message, refreshed, refreshed ? refreshed->vanished() : std::vector<std::pair<uint64_t, uint64_t>>{});
                }));
        } else {
            finish({}, {}, folder, folder->vanished());
        }
    }

    void search(const std::shared_ptr<objects::folder>& folder, const search_query& query, search_callback_t callback) {
        if (!folder) {
            if (callback) callback(make_error_code(errc::invalid_argument), "The folder is empty.", {});
            return;
        }
        const auto caps = caps_of(folder);
        const bool esearch = supports(caps, "ESEARCH", true);
        const bool can_partial = supports(caps, "PARTIAL");
        std::optional<search::partial_range> range;
        search::returns_t returns;
        if (query.page_size > 0 && esearch && can_partial) {
            const uint64_t first = static_cast<uint64_t>(query.page) * query.page_size + 1;
            const uint64_t last = first + query.page_size - 1;
            range = search::partial_range{first, last};
            returns = {search::ret::min, search::ret::max, search::ret::count, search::ret::partial};
        }
        auto on_found = [callback, query, sliced = range.has_value()](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
            if (ec) {
                if (callback) callback(ec, message, {});
                return;
            }
            auto result = to_result(std::dynamic_pointer_cast<found>(obj));
            if (!sliced && query.page_size > 0) {
                const std::size_t first = query.page * query.page_size;
                if (first >= result.uids.size()) result.uids.clear();
                else {
                    const auto last = std::min(result.uids.size(), first + query.page_size);
                    result.uids = std::vector<uint64_t>(result.uids.begin() + static_cast<std::ptrdiff_t>(first),
                        result.uids.begin() + static_cast<std::ptrdiff_t>(last));
                }
            }
            if (callback) callback(ec, message, result);
        };
        if (!returns.empty())
            command::search(folder, query.criteria, returns, object_lambda_t(on_found), numbering::uid, range);
        else
            command::search(folder, query.criteria, object_lambda_t(on_found), numbering::uid);
    }

    void sync_changes(const std::shared_ptr<objects::folder>& folder, const sync_state& since, search_callback_t callback) {
        if (!folder) {
            if (callback) callback(make_error_code(errc::invalid_argument), "The folder is empty.", {});
            return;
        }
        if (!supports(caps_of(folder), "CONDSTORE")) {
            if (callback) callback(make_error_code(errc::capability_missing), "The server does not support CONDSTORE.", {});
            return;
        }
        search_query query;
        query.criteria = search_criteria::modseq(since.mod_seq);
        search(folder, query, std::move(callback));
    }

    void fetch_summary(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, messages_callback_t callback) {
        command::fetch(folder, messages.raw(), std::vector<fetch_item>{}, object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                if (callback) callback(ec, message, ec ? std::vector<message_info>{} : to_messages(obj));
            }));
    }

    void fetch_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, messages_callback_t callback) {
        const std::vector<fetch_item> items = {fetch_item::flags, fetch_item::envelope, fetch_item::size,
            fetch_item::internal_date, fetch_item::structure, fetch_item::body};
        command::fetch(folder, messages.raw(), items, object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                if (callback) callback(ec, message, ec ? std::vector<message_info>{} : to_messages(obj));
            }));
    }

    void fetch_headers(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::vector<std::string>& fields, messages_callback_t callback) {
        fetch_section section;
        section.part.clear();
        section.region = fetch_region::header_fields;
        section.fields = fields;
        section.peek = true;
        command::fetch(folder, messages.raw(), std::vector<fetch_item>{}, std::vector<fetch_section>{section}, object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                if (callback) callback(ec, message, ec ? std::vector<message_info>{} : to_messages(obj));
            }));
    }

    void fetch_attachment(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const attachment& part, messages_callback_t callback) {
        if (part.part.empty()) {
            if (callback) callback(make_error_code(errc::invalid_argument), "The attachment has no part number.", {});
            return;
        }
        fetch_section section;
        section.part = part.part;
        section.region = fetch_region::body;
        section.peek = true;
        command::fetch(folder, messages.raw(), std::vector<fetch_item>{}, std::vector<fetch_section>{section}, object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                if (callback) callback(ec, message, ec ? std::vector<message_info>{} : to_messages(obj));
            }));
    }

    void fetch_text(const std::shared_ptr<objects::folder>& folder, const message_ref& message, text_callback_t callback) {
        command::fetch(folder, message.raw(), std::vector<fetch_item>{fetch_item::body}, object_lambda_t(
            [callback](const error_code& ec, const std::string& msg, const std::shared_ptr<object>& obj) {
                if (ec) { if (callback) callback(ec, msg, {}); return; }
                const auto list = std::dynamic_pointer_cast<messages>(obj);
                if (!list || list->empty()) {
                    if (callback) callback(make_error_code(errc::nonexistent), "No message has been returned.", {});
                    return;
                }
                const auto& first = **list->begin();
                if (!first.content()) {
                    if (callback) callback(make_error_code(errc::protocol_error), "The message has no parsed content.", {});
                    return;
                }
                if (callback) callback(ec, msg, first.content()->plain_text());
            }));
    }

    void upload_message(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
        const callback_t& callback) {
        command::append(conn, folder, mail, callback);
    }

    void upload_parts(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<std::string>& parts,
        const callback_t& callback) {
        std::vector<catenate_part> pieces;
        pieces.reserve(parts.size());
        for (const auto& part : parts) pieces.push_back(catenate_part::text(part));
        command::append(conn, folder, pieces, callback);
    }

    void set_flags(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::initializer_list<flag::flag_t> flags, const bool add, const callback_t& callback) {
        command::store(folder, messages.raw(), add ? store_mode::add : store_mode::remove,
            std::vector<flag::flag_t>(flags), {}, callback);
    }
    void set_keywords(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::initializer_list<std::string> keywords, const bool add, const callback_t& callback) {
        command::store(folder, messages.raw(), add ? store_mode::add : store_mode::remove,
            {}, std::vector<std::string>(keywords), callback);
    }
    void copy_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination, const callback_t& callback) {
        command::copy(folder, messages.raw(), destination, callback);
    }
    void move_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination, const callback_t& callback) {
        command::move(folder, messages.raw(), destination, callback);
    }
    void delete_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const callback_t& callback) {
        set_flags(folder, messages, {flag::deleted}, true, callback);
    }
    void expunge_folder(const std::shared_ptr<objects::folder>& folder, const callback_t& callback) {
        command::expunge(folder, callback);
    }
    void expunge_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const callback_t& callback) {
        command::expunge(folder, messages.raw(), callback);
    }
    void logout(const std::shared_ptr<connection>& conn, const callback_t& callback) {
        command::logout(conn, callback);
    }
    void reconnect(const std::shared_ptr<connection>& conn, const status_lambda_t& callback) {
        if (!conn) {
            if (callback) callback(make_error_code(errc::not_connected), "The connection is empty.");
            return;
        }
        conn->reconnect(callback);
    }
    void auto_reconnect(const std::shared_ptr<connection>& conn, const bool on, const status_lambda_t& on_reconnected) {
        if (!conn) {
            if (on_reconnected) on_reconnected(make_error_code(errc::not_connected), "The connection is empty.");
            return;
        }
        conn->auto_reconnect(on, on_reconnected);
    }

    void set_note(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, const std::string& text,
        const bool shared, const callback_t& callback) {
        annotation_entry entry;
        entry.name = "/comment";
        entry.attributes.push_back({shared ? "value.shared" : "value.priv", text});
        command::store_annotations(folder, messages.raw(), {entry}, callback);
    }

    void get_notes(const std::shared_ptr<objects::folder>& folder, const message_ref& message_set, const bool shared,
        notes_callback_t callback) {
        annotation_request query;
        query.entries = {"/comment"};
        query.attributes = {shared ? "value.shared" : "value.priv"};
        command::fetch(folder, message_set.raw(), std::vector<fetch_item>{}, std::vector<fetch_section>{}, query, object_lambda_t(
            [callback, shared](const error_code& ec, const std::string& msg, const std::shared_ptr<object>& obj) {
                if (ec) { if (callback) callback(ec, msg, {}); return; }
                notes_map result;
                const auto list = std::dynamic_pointer_cast<messages>(obj);
                if (!list) { if (callback) callback(ec, msg, result); return; }
                const std::string attr = shared ? "value.shared" : "value.priv";
                for (const auto& message : *list) {
                    const auto uid = message->uid().value_or(0);
                    for (const auto& item : message->annotations()) {
                        if (item.name != "/comment") continue;
                        for (const auto& attribute : item.attributes)
                            if (attribute.name == attr && attribute.value) result[uid] = *attribute.value;
                    }
                }
                if (callback) callback(ec, msg, result);
            }));
    }

    void set_folder_note(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& text,
        const callback_t& callback) {
        command::set_metadata(conn, folder, "/private/comment", text, callback);
    }

    void get_folder_note(const std::shared_ptr<connection>& conn, const folder_ref& folder, note_callback_t callback) {
        command::get_metadata(conn, folder, {"/private/comment"}, object_lambda_t(
            [callback](const error_code& ec, const std::string& msg, const std::shared_ptr<object>& obj) {
                if (ec) { if (callback) callback(ec, msg, std::nullopt); return; }
                const auto data = std::dynamic_pointer_cast<metadata>(obj);
                if (callback) callback(ec, msg, data ? data->value("/private/comment") : std::nullopt);
            }));
    }

    void grant(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<permission> rights, const callback_t& callback) {
        command::set_acl(conn, folder, account, store_mode::add, to_rights(rights), callback);
    }

    void revoke(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<permission> rights, const callback_t& callback) {
        command::set_acl(conn, folder, account, store_mode::remove, to_rights(rights), callback);
    }

    void grant(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<right> rights, const callback_t& callback) {
        rights_t set;
        for (const auto value : rights) set.insert(value);
        command::set_acl(conn, folder, account, store_mode::add, set, callback);
    }

    void revoke(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<right> rights, const callback_t& callback) {
        rights_t set;
        for (const auto value : rights) set.insert(value);
        command::set_acl(conn, folder, account, store_mode::remove, set, callback);
    }

    void account_limits(const std::shared_ptr<connection>& conn, limits_callback_t callback) {
        command::get_quota(conn, std::string{}, object_lambda_t(
            [callback](const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
                const auto quota_obj = std::dynamic_pointer_cast<::ashprenger::mail::imap::quota>(obj);
                limit_info info;
                if (quota_obj) {
                    if (quota_obj->storage_usage()) info.storage_usage = quota_obj->storage_usage();
                    if (quota_obj->storage_limit()) info.storage_limit = quota_obj->storage_limit();
                    if (quota_obj->message_usage()) info.message_usage = quota_obj->message_usage();
                    if (quota_obj->message_limit()) info.message_limit = quota_obj->message_limit();
                }
                if (callback) callback(ec, message, info);
            }));
    }

    void sort(const std::shared_ptr<objects::folder>& folder, const sort_query& query, const callback_t& callback) {
        const auto caps = caps_of(folder);
        const bool display_supported = supports(caps, "SORT=DISPLAY");
        std::vector<sort_by> order;
        order.reserve(query.order.size());
        for (const auto& item : query.order) {
            sort_key key = sort_key::date;
            switch (item.field) {
                case sort_field::date: key = sort_key::date; break;
                case sort_field::sender: key = sort_key::from; break;
                case sort_field::recipient: key = sort_key::to; break;
                case sort_field::subject: key = sort_key::subject; break;
                case sort_field::size: key = sort_key::size; break;
                case sort_field::display_name: key = display_supported ? sort_key::display : sort_key::from; break;
            }
            order.push_back({key, item.descending, {}, {}});
        }
        command::sort(folder, order, query.criteria, callback);
    }

    void thread(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria, const callback_t& callback) {
        const auto caps = caps_of(folder);
        const auto algorithm = supports(caps, "THREAD=REFERENCES") ? thread_algorithm::references : thread_algorithm::ordered_subject;
        command::thread(folder, algorithm, criteria, callback);
    }

    void reset_collation(const std::shared_ptr<connection>& conn, const callback_t& callback) {
        command::comparator(conn, std::vector<std::string>{"default"}, callback);
    }

    namespace detail {
        struct notify_state : std::enable_shared_from_this<notify_state> {
            std::shared_ptr<connection> conn;
            notify_options options;
            notification_callback_t callback;
            subscription untagged_sub;
            subscription disconnected_sub;
            subscription reconnected_sub;
            std::optional<imap::notify_options> raw_options;
            bool was_auto_idle {false};
            bool active {true};

            void emit(notification_event event) {
                if (!active || !callback) return;
                if (event.type == notification_event::kind::error && event.error == make_error_code(errc::notification_overflow)) {
                    // keep the same code and text
                }
                callback(event);
            }

            void failed(const error_code& ec, const std::string& message) {
                if (!active) return;
                active = false;
                untagged_sub.reset();
                disconnected_sub.reset();
                reconnected_sub.reset();
                notification_event event;
                event.type = ec == make_error_code(errc::notification_overflow)
                    ? notification_event::kind::overflow : notification_event::kind::error;
                event.error = ec;
                event.text = message;
                if (callback) callback(event);
                if (conn) conn->auto_idle(was_auto_idle);
            }

            void on_untagged(const untagged_event& raw) {
                if (!active || raw.solicited) return;
                if (raw.type == untagged_event::kind::status) {
                    if (!options.folder_status) return;
                    const auto status = std::dynamic_pointer_cast<folder_status>(raw.object);
                    if (!status) return;
                    notification_event event;
                    event.type = notification_event::kind::folder_status;
                    event.folder = status->path().empty() ? raw.mailbox : status->path();
                    event.messages = static_cast<uint32_t>(status->messages().value_or(0));
                    if (status->unseen()) event.unseen = static_cast<uint32_t>(*status->unseen());
                    if (status->uid_next()) event.uid_next = static_cast<uint32_t>(*status->uid_next());
                    if (status->uid_validity()) event.uid_validity = static_cast<uint32_t>(*status->uid_validity());
                    emit(std::move(event));
                } else if (raw.type == untagged_event::kind::exists) {
                    if (!options.new_messages) return;
                    notification_event event;
                    event.type = notification_event::kind::new_message;
                    event.folder = raw.mailbox;
                    event.number = raw.number;
                    event.messages = raw.number;
                    emit(std::move(event));
                } else if (raw.type == untagged_event::kind::expunge) {
                    if (!options.expunged) return;
                    notification_event event;
                    event.type = notification_event::kind::message_expunged;
                    event.folder = raw.mailbox;
                    event.number = raw.number;
                    emit(std::move(event));
                } else if (raw.type == untagged_event::kind::fetch) {
                    const auto message = std::dynamic_pointer_cast<imap::message>(raw.object);
                    if (!message) return;
                    if (options.flags_changed) {
                        notification_event event;
                        event.type = notification_event::kind::flags_changed;
                        event.folder = raw.mailbox;
                        event.uid = message->uid().value_or(0);
                        event.number = raw.number;
                        for (const auto value : {flag::seen, flag::answered, flag::flagged, flag::deleted, flag::draft, flag::recent})
                            if (message->has_flag(value)) event.flags.push_back(value);
                        event.keywords.assign(message->keywords().begin(), message->keywords().end());
                        emit(std::move(event));
                    }
                    if (options.annotations_changed && !message->annotations().empty()) {
                        notification_event event;
                        event.type = notification_event::kind::annotation_changed;
                        event.folder = raw.mailbox;
                        event.uid = message->uid().value_or(0);
                        event.number = raw.number;
                        emit(std::move(event));
                    }
                } else if (raw.type == untagged_event::kind::list) {
                    if (!options.mailbox_changes) return;
                    notification_event event;
                    event.type = notification_event::kind::folder_changed;
                    event.folder = raw.mailbox;
                    event.text = raw.mailbox;
                    emit(std::move(event));
                } else if (raw.type == untagged_event::kind::bye) {
                    notification_event event;
                    event.type = notification_event::kind::disconnected;
                    event.text = raw.mailbox;
                    emit(std::move(event));
                }
            }

            void resubscribe() {
                if (!active || !raw_options || !conn) return;
                const std::weak_ptr<notify_state> weak = weak_from_this();
                command::notify(conn, *raw_options, status_lambda_t([weak](const error_code& ec, const std::string& message) {
                    if (const auto self = weak.lock())
                        if (ec) self->failed(ec, message);
                }));
            }

            void stop() {
                if (!active) return;
                active = false;
                untagged_sub.reset();
                disconnected_sub.reset();
                reconnected_sub.reset();
                raw_options.reset();
                if (conn) {
                    const auto conn_ref = conn;
                    const bool restore = was_auto_idle;
                    command::notify_none(conn_ref, status_lambda_t([conn_ref, restore](const error_code&, const std::string&) {
                        conn_ref->auto_idle(restore);
                    }));
                }
            }
        };
    }

    notify_handle::~notify_handle() { reset(); }
    notify_handle& notify_handle::operator=(notify_handle&& other) noexcept {
        if (this != &other) {
            reset();
            state_ = std::move(other.state_);
        }
        return *this;
    }
    void notify_handle::reset() noexcept {
        if (!state_) return;
        auto state = std::exchange(state_, nullptr);
        try { state->stop(); } catch (...) {}
    }
    bool notify_handle::active() const noexcept { return state_ && state_->active; }

    namespace {
        std::vector<notify_event_spec> build_events(const notify_options& options, const bool selected, const bool mailbox_events, const caps_ptr& caps) {
            std::vector<notify_event_spec> events;
            const bool messages = options.new_messages || options.expunged || options.flags_changed
                || options.annotations_changed || options.folder_status;
            if (messages) {
                notify_event_spec fresh{notify_event::message_new, {}};
                if (selected) {
                    fresh.fetch_items = {fetch_item::flags};
                    if (options.include_size) fresh.fetch_items.push_back(fetch_item::size);
                    if (options.include_headers) fresh.fetch_items.push_back(fetch_item::envelope);
                    if (options.include_preview) {
                        if (supports(caps, "PREVIEW")) fresh.fetch_items.push_back(fetch_item::preview);
                        else if (supports(caps, "SNIPPET") || supports(caps, "SNIPPET=FUZZY")) fresh.fetch_items.push_back(fetch_item::snippet);
                    }
                }
                events.push_back(std::move(fresh));
                events.push_back({notify_event::message_expunge, {}});
                if (options.flags_changed) events.push_back({notify_event::flag_change, {}});
                if (options.annotations_changed) events.push_back({notify_event::annotation_change, {}});
            }
            if (mailbox_events && options.mailbox_changes) {
                events.push_back({notify_event::mailbox_name, {}});
                events.push_back({notify_event::subscription_change, {}});
                events.push_back({notify_event::mailbox_metadata_change, {}});
            }
            return events;
        }
    }

    notify_handle notify(const std::shared_ptr<connection>& conn, const notify_options& options, notification_callback_t callback) {
        if (!conn) {
            notification_event event;
            event.type = notification_event::kind::error;
            event.error = make_error_code(errc::not_connected);
            event.text = "The connection is empty.";
            if (callback) callback(event);
            return {};
        }
        if (!supports(caps_of(conn), "NOTIFY")) {
            notification_event event;
            event.type = notification_event::kind::error;
            event.error = make_error_code(errc::capability_missing);
            event.text = "The server does not support NOTIFY.";
            if (callback) callback(event);
            return {};
        }
        ::ashprenger::mail::imap::notify_options opts;
        auto selected_events = build_events(options, true, false, caps_of(conn));
        if (options.watch_selected) {
            notify_group group;
            group.filter = options.delayed ? notify_filter::selected_delayed : notify_filter::selected;
            group.events = selected_events;
            if (!group.events.empty()) opts.groups.push_back(std::move(group));
        }
        const bool need_other_messages = options.new_messages || options.expunged || options.flags_changed
            || options.annotations_changed || options.folder_status;
        const bool need_other = options.watch_inbox || options.watch_personal || options.watch_subscribed
            || !options.folders.empty();
        auto add_group = [&](notify_filter filter, std::vector<std::string> names) {
            notify_group group;
            group.filter = filter;
            group.mailboxes = std::move(names);
            group.events = build_events(options, false, true, caps_of(conn));
            if (!group.events.empty()) opts.groups.push_back(std::move(group));
        };
        if (options.watch_inbox) add_group(notify_filter::mailboxes, {"INBOX"});
        if (options.watch_personal) add_group(notify_filter::personal, {});
        if (options.watch_subscribed) add_group(notify_filter::subscribed, {});
        if (!options.folders.empty()) add_group(options.watch_subtree ? notify_filter::subtree : notify_filter::mailboxes, options.folders);
        if (options.mailbox_changes && !need_other && (!need_other_messages || options.watch_selected)) {
            // mailbox events cannot be put into the selected group
            notify_group group;
            group.filter = notify_filter::personal;
            group.events.push_back({notify_event::mailbox_name, {}});
            group.events.push_back({notify_event::subscription_change, {}});
            group.events.push_back({notify_event::mailbox_metadata_change, {}});
            opts.groups.push_back(std::move(group));
        }
        opts.status_indicator = options.folder_status;
        // The syntax above uses aggregate order {filter, mailboxes, events, none}
        if (opts.groups.empty()) {
            notification_event event;
            event.type = notification_event::kind::error;
            event.error = make_error_code(errc::invalid_argument);
            event.text = "No NOTIFY events are requested.";
            if (callback) callback(event);
            return {};
        }

        auto state = std::make_shared<detail::notify_state>();
        state->conn = conn;
        state->options = options;
        state->callback = std::move(callback);
        state->was_auto_idle = conn->auto_idle();
        if (state->was_auto_idle) conn->auto_idle(false);
        state->raw_options = opts;
        state->untagged_sub = conn->subscribe_untagged([weak = std::weak_ptr(state)](const untagged_event& event) {
            if (const auto self = weak.lock()) self->on_untagged(event);
        });
        state->reconnected_sub = conn->subscribe_reconnected([weak = std::weak_ptr(state)]() {
            if (const auto self = weak.lock()) self->resubscribe();
        });
        state->disconnected_sub = conn->subscribe_disconnected([weak = std::weak_ptr(state)](const disconnect_reason reason, const std::string& message) {
            if (const auto self = weak.lock()) {
                if (!self->active) return;
                notification_event event;
                event.type = notification_event::kind::disconnected;
                event.text = message;
                event.error = reason == disconnect_reason::timeout ? make_error_code(errc::timeout) : error_code {};
                self->emit(std::move(event));
            }
        });
        command::notify(conn, opts, status_lambda_t([weak = std::weak_ptr(state)](const error_code& ec, const std::string& message) {
            if (const auto self = weak.lock())
                if (ec) self->failed(ec, message);
        }));
        return notify_handle(state);
    }

    error_kind classify(const error_code& ec) {
        if (!ec) return error_kind::none;
        if (ec == make_error_code(errc::timeout) || ec == boost::asio::error::timed_out) return error_kind::timeout;
        if (ec == make_error_code(errc::invalid_argument) || ec == make_error_code(errc::capability_missing)) return error_kind::invalid_argument;
        if (ec == make_error_code(errc::authentication_failed) || ec == make_error_code(errc::authorization_failed)
            || ec == make_error_code(errc::already_logged_in) || ec == make_error_code(errc::not_logged_in)
            || ec == make_error_code(errc::login_disabled) || ec == make_error_code(errc::auth_method_unsupported))
            return error_kind::authentication;
        if (ec == make_error_code(errc::no_perm) || ec == make_error_code(errc::over_quota)
            || ec == make_error_code(errc::privacy_required))
            return error_kind::access;
        if (ec == make_error_code(errc::nonexistent) || ec == make_error_code(errc::not_saved)
            || ec == make_error_code(errc::folder_closed))
            return error_kind::not_found;
        if (ec == make_error_code(errc::not_connected) || ec == boost::asio::error::eof
            || ec == boost::asio::error::connection_reset || ec == boost::asio::error::host_not_found
            || ec == boost::asio::error::operation_aborted || ec == make_error_code(errc::encryption_required)
            || ec == make_error_code(errc::starttls_unsupported))
            return error_kind::connection;
        if (ec == make_error_code(errc::protocol_error) || ec == make_error_code(errc::server_bug)
            || ec == make_error_code(errc::temp_fail) || ec == make_error_code(errc::unavailable)
            || ec == make_error_code(errc::parse))
            return error_kind::server;
        if (ec.category() == error_category()) return error_kind::refused;
        return error_kind::unknown;
    }
}
