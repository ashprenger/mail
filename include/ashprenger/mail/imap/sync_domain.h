// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Synchronous wrapper around the asynchronous IMAP Domain API.
// Namespaces: imap::async_domain (callbacks) and imap::sync_domain (blocking calls).
// The object owns its own io_context and a worker thread; do not call its methods from that worker thread.
//

#ifndef ASHPRENGER_MAIL_IMAP_SYNC_DOMAIN_H
#define ASHPRENGER_MAIL_IMAP_SYNC_DOMAIN_H

#include <chrono>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <ashprenger/mail/imap/domain.h>

namespace ashprenger::mail::detail { class async_runner; }

namespace ashprenger::mail::imap::sync_domain {

    using connection_options = async_domain::connection_options;
    using folder_tree_options = async_domain::folder_tree_options;
    using folder_state = async_domain::folder_state;
    using message_ref = async_domain::message_ref;
    using message_info = async_domain::message_info;
    using search_query = async_domain::search_query;
    using search_result = async_domain::search_result;
    using sync_state = async_domain::sync_state;
    using sync_result = async_domain::sync_result;
    using server_details = async_domain::server_details;
    using server_id = async_domain::server_id;
    using limit_info = async_domain::limit_info;
    using permission = async_domain::permission;
    using sort_query = async_domain::sort_query;
    using sort_field = async_domain::sort_field;
    using sort_order = async_domain::sort_order;
    using notify_options = async_domain::notify_options;
    using notification_event = async_domain::notification_event;
    using notification_callback_t = async_domain::notification_callback_t;
    using notes_map = async_domain::notes_map;

    // RAII subscription of the synchronous connection. It keeps the worker alive until reset()/destruction.
    class notify_handle {
        std::shared_ptr<::ashprenger::mail::detail::async_runner> runner_;
        std::shared_ptr<async_domain::notify_handle> handle_;

    public:
        notify_handle(std::shared_ptr<::ashprenger::mail::detail::async_runner> runner,
            std::shared_ptr<async_domain::notify_handle> handle)
            : runner_(std::move(runner)), handle_(std::move(handle)) {}
        ~notify_handle() { reset(); }
        notify_handle(const notify_handle&) = delete;
        notify_handle& operator=(const notify_handle&) = delete;

        void reset() noexcept;
        [[nodiscard]] bool active() const noexcept { return handle_ && handle_->active(); }
    };

    // Blocking IMAP session: connect() and every Domain operation wait for the server and throw
    // std::system_error on failure. Concurrent calls are serialized by an internal mutex.
    class connection {
        std::shared_ptr<::ashprenger::mail::detail::async_runner> runner_;
        std::shared_ptr<imap::connection> inner_;
        mutable std::mutex mutex_;
        std::vector<std::weak_ptr<notify_handle>> notify_handles_;

        void ensure_caller_thread() const;

    public:
        connection(const std::string& host, std::optional<uint16_t> port = std::nullopt,
            const connection_options& options = {});
        ~connection();
        connection(const connection&) = delete;
        connection& operator=(const connection&) = delete;

        // Blocks until the connection, STARTTLS (if configured) and authentication complete; throws on failure.
        void connect(const std::string& user, const std::string& secret);
        // Sends the ID fields and returns the server's ID information.
        server_details server_info(const server_id& id = {});

        // Connection control: LOGOUT, explicit reconnect and toggling automatic reconnect.
        void logout();
        void reconnect();
        void auto_reconnect(bool on);

        // Folders
        void create_folder(const folder_ref& folder);
        void create_folder(const folder_ref& parent, const std::string& name);
        void remove_folder(const folder_ref& folder);
        void rename_folder(const folder_ref& folder, const folder_ref& new_name);
        void subscribe_folder(const folder_ref& folder);
        void unsubscribe_folder(const folder_ref& folder);
        std::shared_ptr<folder_node> list_folders(const folder_tree_options& options = {});
        std::shared_ptr<folder_node> list_children(const std::shared_ptr<folder_node>& parent);
        std::shared_ptr<folder_node> list_subscribed();
        folder_state refresh_status(const folder_ref& folder);
        std::shared_ptr<objects::folder> open_folder(const folder_ref& folder, bool read_only = false);

        // Search / synchronization
        search_result search(const std::shared_ptr<objects::folder>& folder, const search_query& query);
        sync_result sync(const std::shared_ptr<objects::folder>& folder, const sync_state& since);

        // Fetch
        std::vector<message_info> fetch_summary(const std::shared_ptr<objects::folder>& folder, const message_ref& messages);
        std::vector<message_info> fetch_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages);
        std::vector<message_info> fetch_headers(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            const std::vector<std::string>& fields);
        std::vector<message_info> fetch_attachment(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            const attachment& part);
        std::string fetch_text(const std::shared_ptr<objects::folder>& folder, const message_ref& message);

        // Message changes: flags/keywords are added or removed, copy/move change the folder, delete marks the
        // messages as deleted and expunge removes the marked messages (of the whole folder or of the given set).
        void set_flags(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            std::initializer_list<flag::flag_t> flags, bool add);
        void set_keywords(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            std::initializer_list<std::string> keywords, bool add);
        void copy_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            const folder_ref& destination);
        void move_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
            const folder_ref& destination);
        void delete_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages);
        void expunge_folder(const std::shared_ptr<objects::folder>& folder);
        void expunge_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages);

        // Append and notes
        void upload_message(const folder_ref& folder, const mail::message& mail);
        void upload_parts(const folder_ref& folder, const std::vector<std::string>& parts);
        void set_note(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, const std::string& text, bool shared = false);
        notes_map get_notes(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, bool shared = false);
        void set_folder_note(const folder_ref& folder, const std::string& text);
        std::optional<std::string> get_folder_note(const folder_ref& folder);

        // ACL, limits, sorting, threads
        void grant(const folder_ref& folder, const std::string& account, std::initializer_list<permission> rights);
        void revoke(const folder_ref& folder, const std::string& account, std::initializer_list<permission> rights);
        limit_info account_limits();
        std::shared_ptr<found> sort(const std::shared_ptr<objects::folder>& folder, const sort_query& query);
        std::shared_ptr<threads> thread(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria);
        void reset_collation();
        void activate(const std::shared_ptr<objects::folder>& folder);

        // Long-lived notifications keep the callback-based interface (events arrive on the worker thread).
        // The returned handle keeps the worker alive; the destructor of this connection resets active handles
        // and flushes NOTIFY NONE before disconnecting.
        std::shared_ptr<notify_handle> notify(const notify_options& options, notification_callback_t callback);

        // Session state and access to the underlying asynchronous connection (Advanced API).
        [[nodiscard]] bool connected() const;
        [[nodiscard]] const std::shared_ptr<imap::connection>& native() const { return inner_; }
    };
}

#endif //ASHPRENGER_MAIL_IMAP_SYNC_DOMAIN_H
