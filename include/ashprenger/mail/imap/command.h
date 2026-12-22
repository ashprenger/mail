// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 15.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_COMMAND_H
#define ASHPRENGER_MAIL_IMAP_COMMAND_H

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ashprenger/mail/imap/acl_rights.h>
#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/connection.h>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/folder_path.h>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/search_criteria.h>
#include <ashprenger/mail/imap/select_options.h>

namespace ashprenger::mail::imap {
    namespace objects { class folder; }

    // Options of the commands: instead of a long list of positional arguments the user fills a structure
    struct fetch_options {
        explicit fetch_options() = default;
        std::vector<fetch_item> items;          // empty: the usual set of metadata items
        std::vector<fetch_section> sections;
        annotation_request annotation;
        fetch_modifiers modifiers;
    };

    struct store_options {
        explicit store_options() = default;
        store_mode mode {store_mode::add};
        std::vector<flag::flag_t> flags;
        std::vector<std::string> keywords;
        std::optional<uint64_t> unchanged_since;    // CONDSTORE (RFC 7162)
    };

    struct sort_options {
        explicit sort_options() = default;
        std::vector<sort_by> order;
        search_criteria criteria {search_criteria::all()};
        search::returns_t returns;                  // ESORT (RFC 5267)
        numbering by {numbering::uid};
    };

    struct append_options {
        explicit append_options() = default;
        std::vector<flag::flag_t> flags;
        std::vector<std::string> keywords;
        std::optional<std::chrono::sys_seconds> date;
    };

    struct search_options {
        explicit search_options() = default;
        search_criteria criteria {search_criteria::all()};
        search::returns_t returns;                  // ESEARCH (RFC 4731)
        numbering by {numbering::uid};
        std::optional<search::partial_range> partial;   // PARTIAL (RFC 9394)
    };

    // One message of MULTIAPPEND (RFC 3502): the message and its own flags, keywords and date
    struct append_item {
        mail::message mail;
        std::vector<flag::flag_t> flags;
        std::vector<std::string> keywords;
        std::optional<std::chrono::sys_seconds> date;
        std::vector<annotation_entry> annotations;  // ANNOTATION (...) of APPEND (RFC 5257)
    };

    // What the user can ask of the server. The commands do not block: they return at once, the callback is called
    // when the server has answered (see callback_t for the three kinds of callbacks). The commands of one
    // connection are sent one after another in the order they were given, so the next one can be given without
    // waiting for the previous one.
    class command {
    public:

        static void capability(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        static void noop(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        static void logout(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        static void login(const std::shared_ptr<connection>& conn, const std::string& name, const std::string& password, const callback_t& callback = status_lambda_t(nullptr));
        // NOTIFY SET (RFC 5465): registers the server-side push notifications
        static void notify(const std::shared_ptr<connection>& conn, const notify_options& options,
            const callback_t& callback = status_lambda_t(nullptr));
        // NOTIFY NONE: cancels all registrations
        static void notify_none(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));
        // ID: the client tells about itself and gets the information about the server (see objects of the type id).
        // The command is allowed in any state of the session.
        static void id(const std::shared_ptr<connection>& conn, const callback_t& callback);
        static void id(const std::shared_ptr<connection>& conn, const std::vector<std::pair<id_field, std::string>>& fields, const callback_t& callback);
        // STATUS: the numbers about a folder that is not selected (or the selected one) without opening it
        static void status(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<status_item>& items, const callback_t& callback);
        // NAMESPACE: the prefixes and the separators of the folders of the server
        static void namespaces(const std::shared_ptr<connection>& conn, const callback_t& callback);
        // LANGUAGE (RFC 5255): selects the language of human-readable answers; no ranges asks for the available ones
        static void language(const std::shared_ptr<connection>& conn, const std::vector<std::string>& ranges, const callback_t& callback);
        static void language(const std::shared_ptr<connection>& conn, const std::string& range, const callback_t& callback);
        static void language(const std::shared_ptr<connection>& conn, const callback_t& callback);
        static void enable(const std::shared_ptr<connection>& conn, const std::string& capability, const callback_t& callback);
        static void enable(const std::shared_ptr<connection>& conn, const std::vector<std::string>& capabilities, const callback_t& callback);
        static void select(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        // SELECT with parameters: CONDSTORE, ANNOTATE, QRESYNC (RFC 7162)
        static void select(const std::shared_ptr<connection>& conn, const folder_ref& folder, const select_parameters& params, const callback_t& callback);
        static void examine(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void examine(const std::shared_ptr<connection>& conn, const folder_ref& folder, const select_parameters& params, const callback_t& callback);
        static void create(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        // CREATE-SPECIAL-USE (RFC 6154): the created folder is marked with the purpose (\Sent, \Drafts ...)
        static void create(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<purpose_t>& use, const callback_t& callback);
        // The same inside a folder: the full name is parent + separator + name ("Archive" + "/" + "2024");
        // the parent may be a node of the folder tree, its root (an empty path gives a top-level folder) or a name
        static void create(const std::shared_ptr<connection>& conn, const folder_ref& parent, const std::string& name, const callback_t& callback);
        static void remove(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void rename(const std::shared_ptr<connection>& conn, const folder_ref& folder, const folder_ref& new_name, const callback_t& callback);
        static void subscribe(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback = status_lambda_t(nullptr));
        static void unsubscribe(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback = status_lambda_t(nullptr));
        static void list(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void list(const std::shared_ptr<connection>& conn, const folder_ref& folder, const list::options_t& opts, const callback_t& callback);
        static void list(const std::shared_ptr<connection>& conn, const folder_ref& folder, const list::options_t& opts, const list::returns_t& rets, const callback_t& callback);
        // LIST-STATUS (RFC 5819): RETURN (STATUS (items...)) and the status of each returned folder in folder_node::status()
        static void list(const std::shared_ptr<connection>& conn, const folder_ref& folder, const list::options_t& opts, const list::returns_t& rets,
            const std::vector<status_item>& status_items, const callback_t& callback);
        // LIST-EXTENDED (RFC 5258) with RETURN (METADATA (entries...)) as well
        static void list(const std::shared_ptr<connection>& conn, const folder_ref& folder, const list::options_t& opts, const list::returns_t& rets,
            const std::vector<status_item>& status_items, const std::vector<std::string>& metadata_entries, const callback_t& callback);

        // SEARCH: the messages of the selected folder that fit the criteria. The answer is the object of the type
        // found: the numbers of the messages, or their UIDs if the numbering is numbering::uid.
        static void search(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria, const callback_t& callback,
            numbering by = numbering::uid);
        // ESEARCH (RFC 4731): RETURN (MIN MAX ALL COUNT ...). SAVE remembers the result set for "$" (SEARCHRES,
        // RFC 5182); partial asks only a slice of the result set (PARTIAL, RFC 9394; ret::partial must be in returns)
        static void search(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria,
            const search::returns_t& returns, const callback_t& callback, numbering by = numbering::uid,
            const std::optional<search::partial_range>& partial = std::nullopt);
        // SEARCH with all options in one structure
        static void search(const std::shared_ptr<objects::folder>& folder, const search_options& options, const callback_t& callback);

        // The messages of the selected folder. The set of messages tells whether they are told by UIDs or by numbers.
        // CHECK asks the server to save its state of the folder.
        static void check(const std::shared_ptr<objects::folder>& folder, const callback_t& callback = status_lambda_t(nullptr));
        // EXPUNGE: removes all the messages that have the flag flag::deleted. Of a set of UIDs only the messages
        // of the set are removed.
        static void expunge(const std::shared_ptr<objects::folder>& folder, const callback_t& callback = status_lambda_t(nullptr));
        static void expunge(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const callback_t& callback = status_lambda_t(nullptr));
        // STORE: adds, removes or replaces the flags and the keywords of the messages. There is no answer but the result.
        static void store(const std::shared_ptr<objects::folder>& folder, const message_set& messages, store_mode mode,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords, const callback_t& callback = status_lambda_t(nullptr));
        // STORE with UNCHANGEDSINCE (CONDSTORE, RFC 7162): the messages whose MODSEQ is bigger are not changed and
        // the command fails with errc::modified
        static void store(const std::shared_ptr<objects::folder>& folder, const message_set& messages, store_mode mode,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords,
            std::optional<uint64_t> unchanged_since, const callback_t& callback = status_lambda_t(nullptr));
        static void store(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const store_options& options,
            const callback_t& callback = status_lambda_t(nullptr));
        // COPY and MOVE: to another folder
        static void copy(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const folder_ref& destination, const callback_t& callback = status_lambda_t(nullptr));
        static void move(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const folder_ref& destination, const callback_t& callback = status_lambda_t(nullptr));
        // FETCH: the data of the messages without their bodies (objects of the type messages). No items means all.
        static void fetch(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const std::vector<fetch_item>& items, const callback_t& callback);
        // The same with sections: BODY.PEEK[HEADER.FIELDS (...)], BODY[1.2]<0.1024>, BINARY.PEEK[1], BINARY.SIZE[1].
        // The data is in imap::message::sections(); a whole body or HEADER + TEXT is parsed into content()
        static void fetch(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const std::vector<fetch_item>& items,
            const std::vector<fetch_section>& sections, const callback_t& callback);
        // The same with ANNOTATION (entries) (attributes) (RFC 5257); the data is in message::annotations()
        static void fetch(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const std::vector<fetch_item>& items,
            const std::vector<fetch_section>& sections, const annotation_request& annotation, const callback_t& callback);
        // The same with modifiers: (CHANGEDSINCE n) (CONDSTORE, RFC 7162)
        static void fetch(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const std::vector<fetch_item>& items,
            const std::vector<fetch_section>& sections, const annotation_request& annotation, const fetch_modifiers& modifiers,
            const callback_t& callback);
        // FETCH with all options in one structure
        static void fetch(const std::shared_ptr<objects::folder>& folder, const message_set& messages, const fetch_options& options,
            const callback_t& callback);
        // STORE set ANNOTATION (entry (attr value ...)) (RFC 5257); a missing value removes the attribute
        static void store_annotations(const std::shared_ptr<objects::folder>& folder, const message_set& messages,
            const std::vector<annotation_entry>& entries, const callback_t& callback = status_lambda_t(nullptr));
        // CONVERSIONS "source" "target" (RFC 5259): what conversions the server offers
        static void conversions(const std::shared_ptr<connection>& conn, const std::string& source_type, const std::string& target_type,
            const callback_t& callback);
        // CONVERT / UID CONVERT set (params) items: converted parts in objects of the type converted
        static void convert(const std::shared_ptr<objects::folder>& folder, const message_set& messages,
            const conversion_parameters& parameters, const std::vector<convert_item>& items, const callback_t& callback,
            numbering by = numbering::uid);
        // SORT: the messages that fit the criteria in the order of the keys (the object found). The server must
        // support sorting.
        static void sort(const std::shared_ptr<objects::folder>& folder, const std::vector<sort_by>& order, const search_criteria& criteria,
            const callback_t& callback, numbering by = numbering::uid);
        // ESORT (RFC 5267): SORT with RETURN (MIN MAX ALL COUNT ...) and an ESEARCH answer
        static void sort(const std::shared_ptr<objects::folder>& folder, const std::vector<sort_by>& order, const search_criteria& criteria,
            const search::returns_t& returns, const callback_t& callback, numbering by = numbering::uid);
        // SORT/ESORT with all options in one structure
        static void sort(const std::shared_ptr<objects::folder>& folder, const sort_options& options, const callback_t& callback);
        // CANCELUPDATE (RFC 5267, CONTEXT=SEARCH): cancels the contextual search with the given tag
        static void cancelupdate(const std::shared_ptr<objects::folder>& folder, const std::string& tag, const callback_t& callback = status_lambda_t(nullptr));
        // THREAD: the conversations of the messages that fit the criteria (objects of the type threads)
        static void thread(const std::shared_ptr<objects::folder>& folder, thread_algorithm algorithm, const search_criteria& criteria,
            const callback_t& callback, numbering by = numbering::uid);

        // APPEND: puts the message into the folder. The message is rendered by the shared message module (MIME, the
        // national characters are encoded); flags, keywords and the date of receipt are optional.
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
            const callback_t& callback = status_lambda_t(nullptr));
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords,
            const callback_t& callback = status_lambda_t(nullptr));
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords,
            std::chrono::sys_seconds date, const callback_t& callback = status_lambda_t(nullptr));
        // CATENATE (RFC 4469): the message is assembled by the server from text parts and URLs
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<catenate_part>& parts,
            const callback_t& callback = status_lambda_t(nullptr));
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<catenate_part>& parts,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords,
            const callback_t& callback = status_lambda_t(nullptr));
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<catenate_part>& parts,
            const std::vector<flag::flag_t>& flags, const std::vector<std::string>& keywords,
            std::chrono::sys_seconds date, const callback_t& callback = status_lambda_t(nullptr));
        // MULTIAPPEND (RFC 3502): several messages in one APPEND, each with its own flags, keywords and date
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<append_item>& messages,
            const callback_t& callback = status_lambda_t(nullptr));
        // APPEND/CATENATE with the flags, keywords and date in one structure
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const mail::message& mail,
            const append_options& options, const callback_t& callback = status_lambda_t(nullptr));
        static void append(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<catenate_part>& parts,
            const append_options& options, const callback_t& callback = status_lambda_t(nullptr));

        // LSUB: the subscribed folders (IMAP4rev1 only; in IMAP4rev2 use the list with the option subscribed)
        static void lsub(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        // The limits of the account (objects of the type quota). The root is the name of the group of folders.
        static void get_quota(const std::shared_ptr<connection>& conn, const folder_ref& root, const callback_t& callback);
        static void get_quota_of_folder(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void set_quota(const std::shared_ptr<connection>& conn, const folder_ref& root, const std::vector<std::pair<quota_kind, uint64_t>>& limits, const callback_t& callback = status_lambda_t(nullptr));
        // The rights to a folder: of all the accounts (acl), of the account that works (my_rights)
        static void get_acl(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void my_rights(const std::shared_ptr<connection>& conn, const folder_ref& folder, const callback_t& callback);
        static void set_acl(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account, store_mode mode,
            const rights_t& rights, const callback_t& callback = status_lambda_t(nullptr));
        static void delete_acl(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account, const callback_t& callback = status_lambda_t(nullptr));
        // LISTRIGHTS (RFC 4314): what rights may be granted to the account on the folder
        static void listrights(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& account, const callback_t& callback);
        // COMPARATOR (RFC 5255, I18NLEVEL=2): the available comparators, or the active one for the given orderings
        static void comparator(const std::shared_ptr<connection>& conn, const callback_t& callback);
        static void comparator(const std::shared_ptr<connection>& conn, const std::vector<std::string>& orders, const callback_t& callback);
        // The notes of a folder (an empty folder name is the server itself), e.g. "/private/comment"
        static void get_metadata(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::vector<std::string>& entries, const callback_t& callback);
        static void set_metadata(const std::shared_ptr<connection>& conn, const folder_ref& folder, const std::string& entry,
            const std::optional<std::string>& value, const callback_t& callback = status_lambda_t(nullptr));

        // STARTTLS: switches a security::starttls connection to TLS, discards the capabilities and asks for
        // CAPABILITY again before the callback (and before the next queued command).
        static void starttls(const std::shared_ptr<connection>& conn, const callback_t& callback = status_lambda_t(nullptr));

        // COMPRESS=DEFLATE (RFC 4978): both directions are compressed with raw DEFLATE after the OK of the server
        static void compress(const std::shared_ptr<connection>& conn, const std::string& algorithm, const callback_t& callback = status_lambda_t(nullptr));

        // AUTHENTICATE with SASL: PLAIN, LOGIN, XOAUTH2, OAUTHBEARER, SCRAM-SHA-256 or CRAM-MD5. An initial response
        // is sent when the server has SASL-IR; otherwise the server is answered after its continuation.
        static void authenticate(const std::shared_ptr<connection>& conn, auth_method method, const std::string& name, const std::string& secret, const callback_t& callback = status_lambda_t(nullptr));
        // The old names: PLAIN with the user name and the password, and XOAUTH2 with the token of OAuth 2.0
        static void authenticate_plain(const std::shared_ptr<connection>& conn, const std::string& name, const std::string& password, const callback_t& callback = status_lambda_t(nullptr));
        static void authenticate_oauth(const std::shared_ptr<connection>& conn, const std::string& name, const std::string& token, const callback_t& callback = status_lambda_t(nullptr));

        static void close(const std::shared_ptr<objects::folder>& folder, const callback_t& callback = status_lambda_t(nullptr));
        static void unselect(const std::shared_ptr<objects::folder>& folder, const callback_t& callback = status_lambda_t(nullptr));
    };
}

#endif //ASHPRENGER_MAIL_IMAP_COMMAND_H
