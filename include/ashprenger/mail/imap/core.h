// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 02.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_CORE_H
#define ASHPRENGER_MAIL_IMAP_CORE_H

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <string>
#include <unordered_set>
#include <vector>


namespace ashprenger::mail::imap {

    namespace attribute {
        enum attribute_t {
            no_inferiors,
            no_select,
            marked,
            unmarked,
            has_children,
            has_no_children,
            non_existent,
            subscribed,
            remote,
            no_utf8,
            utf8_only,
            all,
            archive,
            drafts,
            flagged,
            important,
            inbox,
            junk,
            sent,
            trash,
            memos,
            scheduled,
            snoozed
        };
    }

    // How the connection is protected
    enum class security {
        tls,        // encrypted from the first byte (usually port 993)
        starttls,   // plain at first, encrypted by the STARTTLS command (usually port 143)
        none        // not encrypted (port 143); the password goes in the open
    };

    // The ways to prove who you are with AUTHENTICATE (SASL)
    enum class auth_method {
        plain,          // AUTHENTICATE PLAIN (RFC 4616)
        login,          // AUTHENTICATE LOGIN
        oauth,          // XOAUTH2, as Gmail and Outlook want it
        oauthbearer,    // OAUTHBEARER (RFC 7628)
        scram_sha256, scram_sha256_plus,   // SCRAM-SHA-256 (RFC 7677); the password does not go to the server
        cram_md5        // CRAM-MD5 (RFC 2195), for old servers
    };

    // What a folder is meant for (RFC 6154 special-use). A folder has no more than one purpose.
    enum class purpose_t { none, all, archive, drafts, flagged, important, inbox, junk, sent, trash, memos, scheduled, snoozed };

    // The fields of the ID command that RFC 2971 defines, both in the request of the client and in the answer
    // of the server
    enum class id_field {
        name,           // name of the program
        version,        // version of the program
        os,             // name of the operating system
        os_version,     // version of the operating system
        vendor,         // vendor of the program
        support_url,    // URL to get support
        address,        // postal address of the vendor
        date,           // date of the build
        command,        // the command line that has started the program
        arguments,      // the arguments of the command line
        environment     // the description of the environment
    };

    // The numbers about a folder that the STATUS command can return
    enum class status_item {
        messages,           // the number of messages
        recent,             // the number of messages with the \Recent flag (RFC 3501 only)
        uid_next,           // the UID that the next message will get
        uid_validity,       // the validity value of UIDs
        unseen,             // the number of messages without the \Seen flag
        deleted,            // the number of messages with the \Deleted flag
        size,               // the size of all messages in bytes
        highest_mod_seq,    // the highest modification sequence (CONDSTORE)
        mailbox_id,         // the unique identifier of the folder (OBJECTID)
        append_limit        // the largest size of a message that can be appended (APPENDLIMIT)
    };

    // How the messages are numbered in a command: by the numbers that change when messages are removed,
    // or by the UIDs that never change
    enum class numbering { sequence, uid };

    // Why the connection has been lost or closed (connection::on_disconnected)
    enum class disconnect_reason {
        bye,        // the server has sent BYE
        network,    // an error of reading or writing the socket
        timeout,    // a command or the keepalive NOOP has timed out
        closed      // disconnect() was called by the user
    };
    using disconnect_callback_t = std::function<void(disconnect_reason reason, const std::string& message)>;
    using bye_callback_t = std::function<void(const std::string& message)>;

    // What an account may do with a folder (RFC 4314)
    enum class right {
        lookup,             // see the folder in the list
        read,               // open the folder and read the messages
        keep_seen,          // change the \Seen flag
        write,              // change the other flags and keywords
        insert,             // add messages to the folder
        post,               // send messages to the folder
        create,             // create subfolders
        delete_folder,      // delete the folder
        delete_messages,    // set the \Deleted flag
        expunge,            // remove the messages marked as deleted
        administer,         // change the rights
        annotate            // ANNOTATE: change annotations (RFC 5257)
    };

    // How the flags of a message are changed
    enum class store_mode { add, remove, replace };

    // The data of a message that FETCH can bring (the UID is always brought)
    enum class fetch_item {
        flags,
        envelope,           // who, to whom, the subject, the date
        size,
        internal_date,      // when the server has received the message
        structure,          // the attachments
        body,               // the whole message as it is (RFC822), in message::body()
        modseq,             // the modification sequence (CONDSTORE)
        savedate,           // when the message was saved in the folder (RFC 8514)
        emailid,            // EMAILID of the message (OBJECTID, RFC 8474)
        threadid,           // THREADID of the message (OBJECTID, RFC 8474)
        preview,            // the server-generated preview (RFC 8970)
        snippet             // a short snippet of the text (SNIPPET)
    };
    // Modifiers of FETCH (put in parentheses after the items)
    struct fetch_modifiers {
        std::optional<uint64_t> changed_since;  // CHANGEDSINCE: only messages with a bigger MODSEQ (CONDSTORE)
    };

    // ANNOTATE (RFC 5257): metadata entries of messages. Attribute names look like "value.priv" / "value.shared".
    struct annotation_attribute {
        std::string name;
        std::optional<std::string> value;       // empty means NIL (removes the attribute in STORE)
    };
    struct annotation_entry {
        std::string name;                       // e.g. "/comment"
        std::vector<annotation_attribute> attributes;
    };
    struct annotation_request {
        std::vector<std::string> entries;       // entry specifiers, may contain * and %
        std::vector<std::string> attributes;    // attribute specifiers, e.g. "value.priv"
    };

    // CONVERT (RFC 5259): the target media type and its conversion parameters
    struct conversion_parameters {
        bool default_conversion {false};        // NIL: the server chooses the target
        std::string target_type;                // e.g. "text/plain"
        std::vector<std::pair<std::string, std::string>> parameters;  // e.g. {{"charset", "utf-8"}}
    };
    enum class convert_item_kind {
        binary,                 // BINARY[section] — converted part data
        binary_size,            // BINARY.SIZE[section]
        bodypart_structure,     // BODYPARTSTRUCTURE[section]
        available_conversions,  // AVAILABLECONVERSIONS[section]
        body_header,            // BODY[HEADER] / BODY[part.HEADER]
        body_mime               // BODY[part.MIME]
    };
    struct convert_item {
        convert_item_kind kind {convert_item_kind::binary};
        std::string part;                       // "" or "1.2" ...
        std::optional<uint64_t> origin;         // partial BINARY
        std::optional<uint64_t> count;
    };

    // A part of the message for APPEND ... CATENATE (RFC 4469): a text (literal) or a URL the server takes itself
    struct catenate_part {
        enum class kind { text, url };
        kind type {kind::text};
        std::string value;
        std::optional<uint64_t> origin;         // URL-PARTIAL: the first byte of the URL body (-PARTIAL=origin.count)
        std::optional<uint64_t> count;
        static catenate_part text(std::string value) { return {kind::text, std::move(value), std::nullopt, std::nullopt}; }
        static catenate_part url(std::string value) { return {kind::url, std::move(value), std::nullopt, std::nullopt}; }
        static catenate_part url(std::string value, uint64_t origin, uint64_t count) {
            return {kind::url, std::move(value), origin, count};
        }
    };

    // What part of the message to tell BODY[...] / BINARY[...] to FETCH
    enum class fetch_region {
        body,               // the body of the part itself ("" - the whole message)
        header,             // HEADER
        text,               // TEXT
        mime,               // MIME (the headers of a part)
        header_fields,      // HEADER.FIELDS (fields...)
        header_fields_not   // HEADER.FIELDS.NOT (fields...)
    };

    // A section of a message for FETCH: BODY.PEEK[section]<origin.count>, BINARY[...] or BINARY.SIZE[...]
    struct fetch_section {
        std::string part;                       // "" (the message) or "1", "1.2", "2.1" ...
        fetch_region region {fetch_region::body};
        std::vector<std::string> fields;        // header_fields: the names of the headers
        bool peek {true};                       // PEEK: the server does not set \Seen
        bool binary {false};                    // BINARY: the decoded data (RFC 3516)
        bool size_only {false};                 // BINARY.SIZE: only the size of the decoded part
        std::optional<uint64_t> origin;         // partial: the first byte
        std::optional<uint64_t> count;          // partial: how many bytes
    };

    // The resources the server may limit
    enum class quota_kind {
        storage,            // the size of all messages, in kilobytes
        message,            // the number of messages
        mailbox,            // the number of folders
        annotation_storage  // the size of the annotations, in kilobytes
    };

    // The order of messages for SORT
    enum class sort_key { arrival, cc, date, from, size, subject, to, display, display_to, annotation };
    struct sort_by {
        sort_key key;
        bool descending {false};
        std::string annotation_entry;       // sort_key::annotation: the entry, e.g. "/altsubject"
        std::string annotation_attribute;   // "value.priv" or "value.shared"
    };

    // How THREAD groups messages into conversations
    enum class thread_algorithm {
        ordered_subject,    // by the subject and the date
        references          // by the replies, as the mail clients do
    };

    // System flags of a message
    struct flag { enum flag_t { seen, answered, flagged, deleted, draft, recent, new_allowed }; };

    // NOTIFY (RFC 5465): server-side push subscriptions
    enum class notify_filter { selected, selected_delayed, inboxes, personal, subscribed, subtree, mailboxes };
    enum class notify_event {
        message_new, message_expunge, flag_change, annotation_change,
        mailbox_name, subscription_change, mailbox_metadata_change, server_metadata_change
    };
    struct notify_event_spec {
        notify_event event {notify_event::message_new};
        std::vector<fetch_item> fetch_items;        // only for MessageNew of selected/selected-delayed
    };
    struct notify_group {
        notify_filter filter {notify_filter::selected};
        std::vector<std::string> mailboxes;         // subtree / mailboxes
        std::vector<notify_event_spec> events;
        bool none {false};                          // events NONE
    };
    struct notify_options {
        bool status_indicator {false};              // NOTIFY SET STATUS ...
        std::vector<notify_group> groups;
    };

    // One untagged response delivered to the raw subscribers (Advanced API)
    class object;
    struct untagged_event {
        enum class kind { status, fetch, exists, expunge, list, vanished, bye, other };
        kind type {kind::other};
        uint32_t number {0};
        std::string mailbox;
        std::shared_ptr<object> object;
        bool solicited {false};     // part of the response of the current command, not an async notification
    };
    using untagged_callback_t = std::function<void(const untagged_event&)>;

    // Return options of ESEARCH (RFC 4731) and its extensions (SEARCHRES, PARTIAL)
    namespace search {
        namespace ret {
            enum ret_t { min, max, all, count, save, partial, context, update };
        }
        using returns_t = std::vector<ret::ret_t>;
        // The slice of the result set asked by RETURN (PARTIAL first:last), positions from 1
        struct partial_range {
            uint64_t first {0};
            uint64_t last {0};
        };
    }

    namespace list {
        namespace opt {
            enum opt_t {
                subscribed, remote, recursive_match, special_use, utf8, utf8_only
            };
        }
        namespace ret {
            enum ret_t {subscribed, children, special_use, status, my_rights, metadata, utf8};

        }
        typedef std::vector<opt::opt_t> options_t;
        typedef std::vector<ret::ret_t> returns_t;
    }


  }

#endif //ASHPRENGER_MAIL_IMAP_CORE_H
