// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Domain API of the IMAP client: folders, messages, queries and actions instead of IMAP commands.
// The raw protocol layer stays available in imap::command and the raw object fields.
//

#ifndef ASHPRENGER_MAIL_IMAP_DOMAIN_H
#define ASHPRENGER_MAIL_IMAP_DOMAIN_H

#include <chrono>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/connection.h>
#include <ashprenger/mail/imap/folder_path.h>
#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/object_folder.h>
#include <ashprenger/mail/imap/object_folder_node.h>
#include <ashprenger/mail/imap/object_folder_status.h>
#include <ashprenger/mail/imap/object_found.h>
#include <ashprenger/mail/imap/object_id.h>
#include <ashprenger/mail/imap/object_message.h>
#include <ashprenger/mail/imap/object_quota.h>
#include <ashprenger/mail/imap/object_threads.h>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/imap/search_criteria.h>

namespace ashprenger::mail::imap::domain {

    // Options of a new connection; the protocol handshake (STARTTLS, best SASL, ENABLE) is done by connect()
    struct connection_options {
        security protection {security::tls};
        bool verify_certificate {true};
        proxy_options proxy {};
        std::chrono::steady_clock::duration command_timeout {std::chrono::seconds(10)};
    };

    std::shared_ptr<connection> create_connection(boost::asio::io_context& io, const std::string& host,
        std::optional<uint16_t> port, const connection_options& options = {});

    // Connects, upgrades with STARTTLS if the connection was created for it, authenticates with the strongest
    // SASL mechanism the server offers and enables the useful extensions (UTF8=ACCEPT, QRESYNC).
    void connect(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& secret,
        const status_lambda_t& callback);

    struct server_details {
        std::string name;
        std::string version;
        std::string vendor;
        std::optional<std::string> support_url;
        std::optional<std::string> address;
        std::optional<std::string> value(const std::string& field) const;
        std::unordered_map<std::string, std::string> fields;
    };
    struct server_id {
        std::string name {"ashprenger-mail"};
        std::string version {"0.1.0"};
        std::string vendor {"ashprenger"};
        std::optional<std::string> support_url;
        std::optional<std::string> address;
    };
    using server_info_callback_t = std::function<void(const error_code&, const std::string&, const server_details&)>;
    // ID with the fields of this client; the answer is the server information
    void server_info(const std::shared_ptr<connection>& conn, server_info_callback_t callback);
    void server_info(const std::shared_ptr<connection>& conn, const server_id& id, server_info_callback_t callback);
    // Selects (or examines when read_only is true) a folder and returns the objects::folder in the callback.
    void open_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, bool read_only,
        const callback_t& callback);

    // Folder tree without LIST/LSUB options and wildcards
    struct folder_tree_options {
        bool with_status {true};
        bool with_rights {false};
        bool with_metadata {false};
        std::vector<std::string> metadata_entries;
        bool subscribed_only {false};
    };
    // Folder management without CREATE/DELETE/RENAME/SUBSCRIBE names
    void create_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder,
        const callback_t& callback = status_lambda_t(nullptr));
    void create_folder(const std::shared_ptr<connection>& conn, const folder_ref& parent, const std::string& name,
        const callback_t& callback = status_lambda_t(nullptr));
    void remove_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder,
        const callback_t& callback = status_lambda_t(nullptr));
    void rename_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const folder_ref& new_name,
        const callback_t& callback = status_lambda_t(nullptr));
    void subscribe_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder,
        const callback_t& callback = status_lambda_t(nullptr));
    void unsubscribe_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder,
        const callback_t& callback = status_lambda_t(nullptr));

    void list_folders(const std::shared_ptr<connection>& conn, const folder_tree_options& options, const callback_t& callback);
    void list_folders(const std::shared_ptr<connection>& conn, const callback_t& callback);
    void list_children(const std::shared_ptr<connection>& conn, const std::shared_ptr<folder_node>& parent, const callback_t& callback);
    void list_subscribed(const std::shared_ptr<connection>& conn, const callback_t& callback);
    std::shared_ptr<folder_node> find_folder(const std::shared_ptr<folder_node>& root, std::string_view name);
    std::shared_ptr<folder_node> special_folder(const std::shared_ptr<folder_node>& root, purpose_t purpose);

    struct folder_state {
        std::string path;
        std::optional<uint32_t> messages, recent, unseen, uid_next, uid_validity;
        std::optional<uint64_t> highest_mod_seq;
        std::optional<std::string> mailbox_id;
    };
    using folder_state_callback_t = std::function<void(const error_code&, const std::string&, const folder_state&)>;
    // Folder status with all usual counters
    void refresh_status(const std::shared_ptr<connection>& conn, const folder_ref& folder, folder_state_callback_t callback);

    // The state for incremental synchronization (UIDVALIDITY + HIGHESTMODSEQ)
    struct sync_state {
        uint32_t uid_validity {0};
        uint64_t mod_seq {0};
        uint32_t uid_next {0};
        std::vector<uint64_t> known_uids;
    };
    struct sync_result {
        std::vector<uint64_t> new_uids;
        std::vector<uint64_t> changed_uids;
        std::vector<std::pair<uint64_t, uint64_t>> removed;
        uint64_t highest_mod_seq {0};
    };
    using sync_callback_t = std::function<void(const error_code&, const std::string&, const sync_result&)>;
    [[nodiscard]] sync_state get_sync_state(const std::shared_ptr<objects::folder>& folder);
    // Full incremental synchronization: QRESYNC/VANISHED when available, MODSEQ search for changes
    void sync(const std::shared_ptr<connection>& conn, const std::shared_ptr<objects::folder>& folder,
        const sync_state& since, sync_callback_t callback);

    // UID-only reference to a set of messages (no sequence numbers in the Domain API)
    class message_ref {
        message_set set_;
        explicit message_ref(message_set set) : set_(std::move(set)) {}

    public:
        static message_ref uid(uint64_t uid) { return message_ref(message_set::uid(uid)); }
        static message_ref all() { return message_ref(message_set::all_uids()); }
        static message_ref from(const found& result) { return message_ref(message_set::uids(result)); }
        template <typename Container>
        static message_ref from_uids(const Container& container) { return message_ref(message_set::uids(container)); }
        [[nodiscard]] const message_set& raw() const { return set_; }
    };

    // Search: the library chooses ESEARCH/PARTIAL and always returns UIDs
    struct search_query {
        search_criteria criteria {search_criteria::all()};
        std::size_t page_size {0};      // 0 means all messages
        std::size_t page {0};           // 0-based page
    };
    struct search_result {
        std::vector<uint64_t> uids;
        std::optional<uint64_t> total;
        std::optional<uint64_t> min;
        std::optional<uint64_t> max;
    };
    using search_callback_t = std::function<void(const error_code&, const std::string&, const search_result&)>;
    void search(const std::shared_ptr<objects::folder>& folder, const search_query& query, search_callback_t callback);
    // Messages changed after the given synchronization state (hides MODSEQ/CHANGEDSINCE/QRESYNC)
    void sync_changes(const std::shared_ptr<objects::folder>& folder, const sync_state& since, search_callback_t callback);

    // Fetch: the protocol items/sections are built by the library
    struct message_info {
        uint32_t number {0};
        uint64_t uid {0};
        std::optional<uint64_t> size;
        std::optional<std::string> subject;
        std::vector<address> from, to, cc;
        std::vector<std::string> parts;             // raw data of fetched headers/attachments
        std::vector<mail::attachment> attachments;
        std::vector<flag::flag_t> flags;
        std::vector<std::string> keywords;
        std::shared_ptr<const mail::message> content;   // parsed mail::message when the body was fetched
        [[nodiscard]] bool has_flag(flag::flag_t value) const;
        [[nodiscard]] bool has_keyword(const std::string& keyword) const;
        [[nodiscard]] std::string text() const;
    };
    using messages_callback_t = std::function<void(const error_code&, const std::string&, const std::vector<message_info>&)>;
    void fetch_summary(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, messages_callback_t callback);
    void fetch_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, messages_callback_t callback);
    void fetch_headers(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::vector<std::string>& fields, messages_callback_t callback);
    void fetch_attachment(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const attachment& part, messages_callback_t callback);
    using text_callback_t = std::function<void(const error_code&, const std::string&, const std::string&)>;
    void fetch_text(const std::shared_ptr<objects::folder>& folder, const message_ref& message, text_callback_t callback);

    // Upload a letter; flags/keywords/annotations are hidden by upload_message
    void upload_message(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
        const callback_t& callback = status_lambda_t(nullptr));
    // Upload a message assembled by the server from text parts (CATENATE is chosen automatically)
    void upload_parts(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<std::string>& parts,
        const callback_t& callback = status_lambda_t(nullptr));

    // Message changes without STORE/COPY/MOVE/EXPUNGE names. Flags are the standard IMAP flags; keywords are
    // user-defined labels. delete_messages marks the messages as deleted; expunge removes them.
    void set_flags(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        std::initializer_list<flag::flag_t> flags, bool add, const callback_t& callback = status_lambda_t(nullptr));
    void set_keywords(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        std::initializer_list<std::string> keywords, bool add, const callback_t& callback = status_lambda_t(nullptr));
    void copy_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination, const callback_t& callback = status_lambda_t(nullptr));
    void move_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination, const callback_t& callback = status_lambda_t(nullptr));
    void delete_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const callback_t& callback = status_lambda_t(nullptr));
    void expunge_folder(const std::shared_ptr<objects::folder>& folder, const callback_t& callback = status_lambda_t(nullptr));
    void expunge_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const callback_t& callback = status_lambda_t(nullptr));

    // Connection control: LOGOUT, reconnect and automatic reconnection
    void logout(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
    void reconnect(const std::shared_ptr<connection>& conn, const status_lambda_t& callback);
    void auto_reconnect(const std::shared_ptr<connection>& conn, bool on, const status_lambda_t& on_reconnected = nullptr);

    // Message notes (ANNOTATE): the entry "/comment" and the value.priv/shared attributes are internal
    void set_note(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, const std::string& text,
        bool shared, const callback_t& callback = status_lambda_t(nullptr));
    using notes_map = std::unordered_map<uint64_t, std::string>;
    using notes_callback_t = std::function<void(const error_code&, const std::string&, const notes_map&)>;
    void get_notes(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, bool shared,
        notes_callback_t callback);

    // Folder note (METADATA "/private/comment")
    void set_folder_note(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& text,
        const callback_t& callback = status_lambda_t(nullptr));
    using note_callback_t = std::function<void(const error_code&, const std::string&, std::optional<std::string>)>;
    void get_folder_note(const std::shared_ptr<connection>& conn, const folder_ref& folder, note_callback_t callback);

    // Semantic permissions independent of the ACL letters
    enum class permission { lookup, read, keep_seen, write, insert, post, create, delete_folder, delete_messages, expunge, administer, annotate };
    // ACL: semantic grant/revoke; the raw rights and letters stay in the Advanced API
    void grant(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<permission> rights, const callback_t& callback = status_lambda_t(nullptr));
    void revoke(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<permission> rights, const callback_t& callback = status_lambda_t(nullptr));
    // Advanced raw variants
    void grant(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<right> rights, const callback_t& callback = status_lambda_t(nullptr));
    void revoke(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account,
        std::initializer_list<right> rights, const callback_t& callback = status_lambda_t(nullptr));

    struct limit_info {
        std::optional<uint64_t> storage_usage, storage_limit, message_usage, message_limit;
    };
    using limits_callback_t = std::function<void(const error_code&, const std::string&, const limit_info&)>;
    // Account limits (QUOTA)
    void account_limits(const std::shared_ptr<connection>& conn, limits_callback_t callback);

    // Sorting and conversations without SORT keys/THREAD algorithms
    enum class sort_field { date, sender, recipient, subject, size, display_name };
    struct sort_order {
        sort_field field {sort_field::date};
        bool descending {false};
    };
    struct sort_query {
        std::vector<sort_order> order;
        search_criteria criteria {search_criteria::all()};
    };
    void sort(const std::shared_ptr<objects::folder>& folder, const sort_query& query, const callback_t& callback);
    void thread(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria, const callback_t& callback);

    // Reset the active collation to the server default
    void reset_collation(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));

    // Server-side notifications (NOTIFY, RFC 5465) as domain subscriptions
    struct notify_options {
        bool watch_selected {true};
        bool watch_inbox {false};
        bool watch_personal {false};
        bool watch_subscribed {false};
        std::vector<std::string> folders;
        bool watch_subtree {false};

        bool new_messages {true};
        bool expunged {true};
        bool flags_changed {false};
        bool annotations_changed {false};
        bool mailbox_changes {false};
        bool folder_status {true};
        bool delayed {false};

        bool include_headers {false};
        bool include_preview {false};
        bool include_size {true};
    };

    struct notification_event {
        enum class kind {
            new_message, message_expunged, flags_changed, annotation_changed,
            folder_changed, folder_status, alert, disconnected, overflow, error
        };
        kind type {kind::error};
        error_code error;
        std::string folder;
        uint64_t uid {0};
        uint32_t number {0};
        uint32_t messages {0};
        std::optional<uint32_t> unseen;
        std::optional<uint32_t> uid_next;
        std::optional<uint32_t> uid_validity;
        std::vector<flag::flag_t> flags;
        std::vector<std::string> keywords;
        std::optional<std::string> subject;
        std::optional<std::string> preview;
        std::string text;
    };

    using notification_callback_t = std::function<void(const notification_event&)>;

    namespace detail { struct notify_state; }

    class notify_handle {
        std::shared_ptr<detail::notify_state> state_;

    public:
        notify_handle() = default;
        explicit notify_handle(std::shared_ptr<detail::notify_state> state) : state_(std::move(state)) {}
        ~notify_handle();
        notify_handle(notify_handle&&) noexcept = default;
        notify_handle& operator=(notify_handle&&) noexcept;
        notify_handle(const notify_handle&) = delete;
        notify_handle& operator=(const notify_handle&) = delete;
        void reset() noexcept;
        [[nodiscard]] bool active() const noexcept;
    };

    // Registers server-side notifications; the returned handle unregisters them (NOTIFY NONE) when destroyed/reset
    // and restores automatic IDLE.
    [[nodiscard]] notify_handle notify(const std::shared_ptr<connection>& conn, const notify_options& options,
        notification_callback_t callback);

    // Domain classification of errors; raw errc values remain available
    enum class error_kind { none, connection, authentication, access, not_found, timeout, refused, server, invalid_argument, unknown };
    [[nodiscard]] error_kind classify(const error_code& ec);
}

#endif //ASHPRENGER_MAIL_IMAP_DOMAIN_H

namespace ashprenger::mail::imap {
    // Explicit name for the asynchronous Domain API (the old name domain stays as an alias)
    namespace async_domain = domain;
}
