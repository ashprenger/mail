// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_SEARCH_CRITERIA_H
#define ASHPRENGER_MAIL_SEARCH_CRITERIA_H

#include <chrono>
#include <string>
#include <utility>

#include <ashprenger/mail/imap/core.h>

namespace ashprenger::mail::imap {

    // What the SEARCH command looks for. The criteria are built from the functions and combined:
    //   search_criteria::unseen() && (search_criteria::from("anna") || search_criteria::from("bob"))
    // The user needs no knowledge of the syntax of the protocol; the text is made by the library.
    class search_criteria {
        std::string text_;
        bool valid_ {true};
        bool condstore_ {false};        // the criteria need CONDSTORE (MODSEQ)
        bool within_ {false};           // the criteria need WITHIN (OLDER/YOUNGER, RFC 5032)
        bool savedate_ {false};         // the criteria need SAVEDATE (RFC 8514)

        search_criteria(std::string text, const bool valid = true, const bool condstore = false,
            const bool within = false, const bool savedate = false)
            : text_(std::move(text)), valid_(valid), condstore_(condstore), within_(within), savedate_(savedate) {}

        static search_criteria with_text(std::string_view key, const std::string& value);
        static search_criteria with_date(std::string_view key, std::chrono::year_month_day date);
        static search_criteria with_number(std::string_view key, uint64_t value);

    public:
        // All messages
        static search_criteria all();

        // The flags of the message
        static search_criteria with_flag(flag::flag_t flag);
        static search_criteria without_flag(flag::flag_t flag);
        static search_criteria with_keyword(const std::string& keyword);
        static search_criteria without_keyword(const std::string& keyword);

        // The header and the text of the message
        static search_criteria from(const std::string& text);
        static search_criteria to(const std::string& text);
        static search_criteria cc(const std::string& text);
        static search_criteria bcc(const std::string& text);
        static search_criteria subject(const std::string& text);
        static search_criteria body(const std::string& text);
        static search_criteria text(const std::string& text);           // header and body
        static search_criteria header(const std::string& field, const std::string& text);

        // The date when the server has received the message
        static search_criteria received_before(std::chrono::year_month_day date);
        static search_criteria received_on(std::chrono::year_month_day date);
        static search_criteria received_since(std::chrono::year_month_day date);
        // The date in the header of the message
        static search_criteria sent_before(std::chrono::year_month_day date);
        static search_criteria sent_on(std::chrono::year_month_day date);
        static search_criteria sent_since(std::chrono::year_month_day date);

        // The size of the message in bytes
        static search_criteria larger(uint64_t bytes);
        static search_criteria smaller(uint64_t bytes);

        // The messages with the UIDs from first to last
        static search_criteria uid_range(uint64_t first, uint64_t last);
        // The result set saved by the previous SEARCH with RETURN (SAVE) (SEARCHRES, RFC 5182)
        static search_criteria saved();
        // ANNOTATE (RFC 5257): the messages with the annotation value; attribute is value, value.priv or value.shared
        static search_criteria annotation(const std::string& entry, const std::string& attribute, const std::string& value);

        // CONDSTORE (RFC 7162): the messages with a modification sequence >= mod_seq
        static search_criteria modseq(uint64_t mod_seq);
        // WITHIN (RFC 5032): the messages received more/less than the given number of seconds ago
        static search_criteria older(std::chrono::seconds seconds);
        static search_criteria younger(std::chrono::seconds seconds);
        // SAVEDATE (RFC 8514): the date when the message was saved in the folder
        static search_criteria saved_before(std::chrono::year_month_day date);
        static search_criteria saved_on(std::chrono::year_month_day date);
        static search_criteria saved_since(std::chrono::year_month_day date);

        // Both criteria, one of them, not the criterion
        [[nodiscard]] search_criteria operator&&(const search_criteria& other) const;
        [[nodiscard]] search_criteria operator||(const search_criteria& other) const;
        [[nodiscard]] search_criteria operator!() const;

        // False if a text cannot be sent (it contains NUL), the command is refused then
        [[nodiscard]] bool valid() const;
        // What the criteria need from the server
        [[nodiscard]] bool requires_condstore() const;
        [[nodiscard]] bool requires_within() const;
        [[nodiscard]] bool requires_savedate() const;

    private:
        friend class command;
        // The criteria as the protocol wants them
        [[nodiscard]] const std::string& str() const;
    };
}

#endif //ASHPRENGER_MAIL_SEARCH_CRITERIA_H
