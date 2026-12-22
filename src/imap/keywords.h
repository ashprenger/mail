// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_KEYWORDS_H
#define ASHPRENGER_MAIL_IMAP_KEYWORDS_H

// Protocol keywords and their tables. They are used inside the library only, the user works with the enums of core.h.

#include <cctype>
#include <optional>
#include <string_view>
#include <unordered_map>

#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/errors.h>

namespace ashprenger::mail::imap {
    constexpr std::string_view const_str_ok = "OK";
    constexpr std::string_view const_str_no = "NO";
    constexpr std::string_view const_str_bad = "BAD";
    constexpr std::string_view const_str_bye = "BYE";

    // Codes of NO and BAD responses (upper-case, as lexis::text_code::name) and the errors they are reported as
    inline const std::unordered_map<std::string_view, errc> response_errors = {
        {"ALERT", errc::alert}, {"ALREADYEXISTS", errc::already_exists}, {"ANNOTATE", errc::annotate},
        {"AUTHENTICATIONFAILED", errc::authentication_failed}, {"AUTHORIZATIONFAILED", errc::authorization_failed},
        {"BADCHARSET", errc::bad_charset}, {"BADCOMPARATOR", errc::bad_comparator}, {"BADEVENT", errc::bad_event},
        {"BADURL", errc::bad_url}, {"CANNOT", errc::cannot}, {"CLIENTBUG", errc::client_bug},
        {"COMPRESSIONACTIVE", errc::compression_active}, {"CONTACTADMIN", errc::contact_admin},
        {"CORRUPTION", errc::corruption}, {"EXPIRED", errc::expired}, {"EXPUNGEISSUED", errc::expunge_issued},
        {"HASCHILDREN", errc::has_children}, {"INPROGRESS", errc::in_progress}, {"INUSE", errc::in_use},
        {"LIMIT", errc::limit}, {"MAXCONVERTMESSAGES", errc::max_convert_messages},
        {"MAXCONVERTPARTS", errc::max_convert_parts}, {"METADATA", errc::metadata}, {"MODIFIED", errc::modified},
        {"NOTIFICATIONOVERFLOW", errc::notification_overflow}, {"NOPERM", errc::no_perm}, {"NONEXISTENT", errc::nonexistent}, {"NOUPDATE", errc::no_update},
        {"NOTSAVED", errc::not_saved}, {"OVERQUOTA", errc::over_quota}, {"PARSE", errc::parse},
        {"PRIVACYREQUIRED", errc::privacy_required}, {"REFERRAL", errc::referral}, {"SERVERBUG", errc::server_bug},
        {"TEMPFAIL", errc::temp_fail}, {"TOOBIG", errc::too_big}, {"TOOFEW", errc::too_few},
        {"TOOMANY", errc::too_many}, {"TRYCREATE", errc::try_create}, {"UIDREQUIRED", errc::uid_required},
        {"UNAVAILABLE", errc::unavailable}, {"UNDEFINED-FILTER", errc::undefined_filter},
        {"UNKNOWN-CTE", errc::unknown_cte}, {"USEATTR", errc::use_attr}
    };

    // The name of a field of the ID command as the protocol calls it
    inline std::string_view id_field_name(const id_field field) {
        switch (field) {
            case id_field::name: return "name";
            case id_field::version: return "version";
            case id_field::os: return "os";
            case id_field::os_version: return "os-version";
            case id_field::vendor: return "vendor";
            case id_field::support_url: return "support-url";
            case id_field::address: return "address";
            case id_field::date: return "date";
            case id_field::command: return "command";
            case id_field::arguments: return "arguments";
            case id_field::environment: return "environment";
        }
        return {};
    }

    // The names of the items of the STATUS command
    inline std::string_view status_item_name(const status_item item) {
        switch (item) {
            case status_item::messages: return "MESSAGES";
            case status_item::recent: return "RECENT";
            case status_item::uid_next: return "UIDNEXT";
            case status_item::uid_validity: return "UIDVALIDITY";
            case status_item::unseen: return "UNSEEN";
            case status_item::deleted: return "DELETED";
            case status_item::size: return "SIZE";
            case status_item::highest_mod_seq: return "HIGHESTMODSEQ";
            case status_item::mailbox_id: return "MAILBOXID";
            case status_item::append_limit: return "APPENDLIMIT";
        }
        return {};
    }

    // The item of the STATUS command by its name, which is case-insensitive
    inline std::optional<status_item> status_item_from_text(const std::string_view word) {
        static constexpr status_item items[] = {
            status_item::messages, status_item::recent, status_item::uid_next, status_item::uid_validity,
            status_item::unseen, status_item::deleted, status_item::size, status_item::highest_mod_seq,
            status_item::mailbox_id, status_item::append_limit};
        for (const auto item : items) {
            const auto name = status_item_name(item);
            if (name.size() != word.size()) continue;
            bool same = true;
            for (std::size_t i = 0; same && i < name.size(); ++i)
                same = std::toupper(static_cast<unsigned char>(word[i])) == name[i];
            if (same) return item;
        }
        return std::nullopt;
    }

    // The names of the flags of a message
    inline std::string_view flag_name(const flag::flag_t value) {
        switch (value) {
            case flag::seen: return "\\Seen";
            case flag::answered: return "\\Answered";
            case flag::flagged: return "\\Flagged";
            case flag::deleted: return "\\Deleted";
            case flag::draft: return "\\Draft";
            case flag::recent: return "\\Recent";
            case flag::new_allowed: return "\\*";
        }
        return {};
    }

    // The letters of the rights (RFC 4314); the old letters c and d are accepted from the servers
    inline char right_letter(const right value) {
        switch (value) {
            case right::lookup: return 'l';
            case right::read: return 'r';
            case right::keep_seen: return 's';
            case right::write: return 'w';
            case right::insert: return 'i';
            case right::post: return 'p';
            case right::create: return 'k';
            case right::delete_folder: return 'x';
            case right::delete_messages: return 't';
            case right::expunge: return 'e';
            case right::administer: return 'a';
            case right::annotate: return 'n';
        }
        return '?';
    }

    inline std::optional<right> right_from_letter(const char letter) {
        switch (letter) {
            case 'l': return right::lookup;
            case 'r': return right::read;
            case 's': return right::keep_seen;
            case 'w': return right::write;
            case 'i': return right::insert;
            case 'p': return right::post;
            case 'k': case 'c': return right::create;
            case 'x': return right::delete_folder;
            case 't': return right::delete_messages;
            case 'e': return right::expunge;
            case 'a': return right::administer;
            case 'n': return right::annotate;
            case 'd': return right::delete_messages;
            default: return std::nullopt;
        }
    }

    // The names of the resources of QUOTA
    inline std::string_view quota_kind_name(const quota_kind value) {
        switch (value) {
            case quota_kind::storage: return "STORAGE";
            case quota_kind::message: return "MESSAGE";
            case quota_kind::mailbox: return "MAILBOX";
            case quota_kind::annotation_storage: return "ANNOTATION-STORAGE";
        }
        return {};
    }

    inline std::optional<quota_kind> quota_kind_from_text(const std::string_view word) {
        for (const auto value : {quota_kind::storage, quota_kind::message, quota_kind::mailbox, quota_kind::annotation_storage}) {
            const auto name = quota_kind_name(value);
            if (name.size() != word.size()) continue;
            bool same = true;
            for (std::size_t i = 0; same && i < name.size(); ++i)
                same = std::toupper(static_cast<unsigned char>(word[i])) == name[i];
            if (same) return value;
        }
        return std::nullopt;
    }

    // The keys of SORT and the algorithms of THREAD
    inline std::string_view sort_key_name(const sort_key value) {
        switch (value) {
            case sort_key::arrival: return "ARRIVAL";
            case sort_key::cc: return "CC";
            case sort_key::date: return "DATE";
            case sort_key::from: return "FROM";
            case sort_key::size: return "SIZE";
            case sort_key::subject: return "SUBJECT";
            case sort_key::to: return "TO";
            case sort_key::display: return "DISPLAYFROM";     // SORT=DISPLAY (RFC 5957)
            case sort_key::display_to: return "DISPLAYTO";
            case sort_key::annotation: return "ANNOTATION";
        }
        return {};
    }

    inline std::string_view purpose_attribute_name(const purpose_t value) {
        switch (value) {
            case purpose_t::all: return "\\All";
            case purpose_t::archive: return "\\Archive";
            case purpose_t::drafts: return "\\Drafts";
            case purpose_t::flagged: return "\\Flagged";
            case purpose_t::important: return "\\Important";
            case purpose_t::inbox: return "\\Inbox";
            case purpose_t::junk: return "\\Junk";
            case purpose_t::sent: return "\\Sent";
            case purpose_t::trash: return "\\Trash";
            case purpose_t::memos: return "\\Memos";
            case purpose_t::scheduled: return "\\Scheduled";
            case purpose_t::snoozed: return "\\Snoozed";
            case purpose_t::none: return {};
        }
        return {};
    }

    inline std::string_view thread_algorithm_name(const thread_algorithm value) {
        return value == thread_algorithm::references ? "REFERENCES" : "ORDEREDSUBJECT";
    }

    // The items of FETCH
    inline std::string_view fetch_item_name(const fetch_item value) {
        switch (value) {
            case fetch_item::flags: return "FLAGS";
            case fetch_item::envelope: return "ENVELOPE";
            case fetch_item::size: return "RFC822.SIZE";
            case fetch_item::internal_date: return "INTERNALDATE";
            case fetch_item::structure: return "BODYSTRUCTURE";
            case fetch_item::body: return "BODY.PEEK[]";
            case fetch_item::modseq: return "MODSEQ";
            case fetch_item::savedate: return "SAVEDATE";
            case fetch_item::emailid: return "EMAILID";
            case fetch_item::threadid: return "THREADID";
            case fetch_item::preview: return "PREVIEW";
            case fetch_item::snippet: return "SNIPPET";
        }
        return {};
    }

    namespace attribute {
        // The names are case-insensitive for the server, see lexis::iequals
        inline const std::unordered_map<std::string_view, attribute_t> type = {
            {"\\Noinferiors", no_inferiors},
            {"\\Noselect", no_select},
            {"\\Marked", marked},
            {"\\Unmarked", unmarked},
            {"\\HasChildren", has_children},
            {"\\HasNoChildren", has_no_children},
            {"\\NonExistent", non_existent},
            {"\\Subscribed", subscribed},
            {"\\Remote", remote},
            {"\\NoUTF8", no_utf8},
            {"\\UTF8Only", utf8_only},
            {"\\All", all},
            {"\\Archive", archive},
            {"\\Drafts", drafts},
            {"\\Flagged", flagged},
            {"\\Important", important},
            {"\\Inbox", inbox},
            {"\\Junk", junk},
            {"\\Sent", sent},
            {"\\Trash", trash},
            {"\\Memos", memos},
            {"\\Scheduled", scheduled},
            {"\\Snoozed", snoozed}
        };
    }

    namespace list {
        namespace opt {
            inline const std::unordered_map<std::string_view, opt_t> type = {
                {"SUBSCRIBED", subscribed},
                {"REMOTE", remote},
                {"RECURSIVEMATCH", recursive_match},
                {"SPECIAL-USE", special_use},
                {"UTF8", utf8},
                {"UTF8ONLY", utf8_only},
            };
            inline static std::unordered_map<opt_t, std::string_view> name = {
                {subscribed, "SUBSCRIBED"},
                {remote, "REMOTE"},
                {recursive_match, "RECURSIVEMATCH"},
                {special_use, "SPECIAL-USE"},
                {utf8, "UTF8"},
                {utf8_only, "UTF8ONLY"},
            };
        }
        namespace ret {
            inline const std::unordered_map<ret_t, std::string_view> name = {
                {subscribed, "SUBSCRIBED"},
                {children, "CHILDREN"},
                {special_use, "SPECIAL-USE"},
                {status, "STATUS"},
                {my_rights, "MYRIGHTS"},
                {metadata, "METADATA"},
                {utf8, "UTF8"}
            };
        }
    }

    namespace status {
        enum status_t { ok, no, bad, preauth, bye };

        // Status keyword of a response line (case-insensitive); empty for any other word
        inline std::optional<status_t> from_text(const std::string_view word) {
            static constexpr std::pair<std::string_view, status_t> names[] = {
                {"OK", ok}, {"NO", no}, {"BAD", bad}, {"PREAUTH", preauth}, {"BYE", bye}};
            for (const auto& [name, status] : names) {
                if (name.size() != word.size()) continue;
                bool same = true;
                for (std::size_t i = 0; same && i < name.size(); ++i)
                    same = std::toupper(static_cast<unsigned char>(word[i])) == name[i];
                if (same) return status;
            }
            return std::nullopt;
        }
    }
}

#endif //ASHPRENGER_MAIL_IMAP_KEYWORDS_H
