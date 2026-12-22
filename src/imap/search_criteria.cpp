// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The texts of the search criteria as the protocol wants them
//

#include <ashprenger/mail/imap/search_criteria.h>

#include "lexis.h"

namespace ashprenger::mail::imap {
    search_criteria search_criteria::with_text(const std::string_view key, const std::string& value) {
        const auto quoted = lexis::quote(value);
        if (!quoted) return {"", false};
        return {std::string(key) + " " + *quoted};
    }

    search_criteria search_criteria::with_date(const std::string_view key, const std::chrono::year_month_day date) {
        static constexpr const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        if (!date.ok()) return {"", false};
        return {std::string(key) + " " + std::to_string(static_cast<unsigned>(date.day())) + "-"
            + months[static_cast<unsigned>(date.month()) - 1] + "-" + std::to_string(static_cast<int>(date.year()))};
    }

    search_criteria search_criteria::with_number(const std::string_view key, const uint64_t value) {
        return {std::string(key) + " " + std::to_string(value)};
    }

    search_criteria search_criteria::all() { return {"ALL"}; }

    search_criteria search_criteria::with_flag(const flag::flag_t flag) {
        switch (flag) {
            case flag::seen: return {"SEEN"};
            case flag::answered: return {"ANSWERED"};
            case flag::flagged: return {"FLAGGED"};
            case flag::deleted: return {"DELETED"};
            case flag::draft: return {"DRAFT"};
            case flag::recent: return {"RECENT"};       // RFC 3501 only
            default: return {"", false};
        }
    }

    search_criteria search_criteria::without_flag(const flag::flag_t flag) {
        switch (flag) {
            case flag::seen: return {"UNSEEN"};
            case flag::answered: return {"UNANSWERED"};
            case flag::flagged: return {"UNFLAGGED"};
            case flag::deleted: return {"UNDELETED"};
            case flag::draft: return {"UNDRAFT"};
            case flag::recent: return {"OLD"};          // RFC 3501 only
            default: return {"", false};
        }
    }

    search_criteria search_criteria::with_keyword(const std::string& keyword) {
        if (!lexis::is_atom(keyword)) return {"", false};
        return {"KEYWORD " + keyword};
    }

    search_criteria search_criteria::without_keyword(const std::string& keyword) {
        if (!lexis::is_atom(keyword)) return {"", false};
        return {"UNKEYWORD " + keyword};
    }

    search_criteria search_criteria::from(const std::string& text) { return with_text("FROM", text); }
    search_criteria search_criteria::to(const std::string& text) { return with_text("TO", text); }
    search_criteria search_criteria::cc(const std::string& text) { return with_text("CC", text); }
    search_criteria search_criteria::bcc(const std::string& text) { return with_text("BCC", text); }
    search_criteria search_criteria::subject(const std::string& text) { return with_text("SUBJECT", text); }
    search_criteria search_criteria::body(const std::string& text) { return with_text("BODY", text); }
    search_criteria search_criteria::text(const std::string& text) { return with_text("TEXT", text); }

    search_criteria search_criteria::header(const std::string& field, const std::string& text) {
        const auto quoted_field = lexis::quote(field);
        const auto quoted_text = lexis::quote(text);
        if (!quoted_field || !quoted_text) return {"", false};
        return {"HEADER " + *quoted_field + " " + *quoted_text};
    }

    search_criteria search_criteria::received_before(const std::chrono::year_month_day date) { return with_date("BEFORE", date); }
    search_criteria search_criteria::received_on(const std::chrono::year_month_day date) { return with_date("ON", date); }
    search_criteria search_criteria::received_since(const std::chrono::year_month_day date) { return with_date("SINCE", date); }
    search_criteria search_criteria::sent_before(const std::chrono::year_month_day date) { return with_date("SENTBEFORE", date); }
    search_criteria search_criteria::sent_on(const std::chrono::year_month_day date) { return with_date("SENTON", date); }
    search_criteria search_criteria::sent_since(const std::chrono::year_month_day date) { return with_date("SENTSINCE", date); }

    search_criteria search_criteria::larger(const uint64_t bytes) { return with_number("LARGER", bytes); }
    search_criteria search_criteria::smaller(const uint64_t bytes) { return with_number("SMALLER", bytes); }

    search_criteria search_criteria::uid_range(const uint64_t first, const uint64_t last) {
        return {"UID " + std::to_string(first) + ":" + std::to_string(last)};
    }

    search_criteria search_criteria::saved() {
        return {"$"};
    }

    search_criteria search_criteria::annotation(const std::string& entry, const std::string& attribute, const std::string& value) {
        if (attribute != "value" && attribute != "value.priv" && attribute != "value.shared") return {"", false};
        const auto quoted_entry = lexis::quote(entry);
        const auto quoted_value = lexis::quote(value);
        if (!quoted_entry || !quoted_value) return {"", false};
        return {"ANNOTATION " + *quoted_entry + " " + attribute + " " + *quoted_value};
    }

    search_criteria search_criteria::modseq(const uint64_t mod_seq) {
        return {std::string("MODSEQ ") + std::to_string(mod_seq), true, true};
    }

    search_criteria search_criteria::older(const std::chrono::seconds seconds) {
        const auto n = seconds.count();
        if (n <= 0) return {"", false, false, true};
        return {"OLDER " + std::to_string(n), true, false, true};
    }

    search_criteria search_criteria::younger(const std::chrono::seconds seconds) {
        const auto n = seconds.count();
        if (n <= 0) return {"", false, false, true};
        return {"YOUNGER " + std::to_string(n), true, false, true};
    }

    search_criteria search_criteria::saved_before(const std::chrono::year_month_day date) {
        auto c = with_date("SAVEDBEFORE", date);
        c.savedate_ = true;
        return c;
    }

    search_criteria search_criteria::saved_on(const std::chrono::year_month_day date) {
        auto c = with_date("SAVEDON", date);
        c.savedate_ = true;
        return c;
    }

    search_criteria search_criteria::saved_since(const std::chrono::year_month_day date) {
        auto c = with_date("SAVEDSINCE", date);
        c.savedate_ = true;
        return c;
    }

    search_criteria search_criteria::operator&&(const search_criteria& other) const {
        return {"(" + text_ + " " + other.text_ + ")", valid_ && other.valid_,
            condstore_ || other.condstore_, within_ || other.within_, savedate_ || other.savedate_};
    }

    search_criteria search_criteria::operator||(const search_criteria& other) const {
        return {"OR (" + text_ + ") (" + other.text_ + ")", valid_ && other.valid_,
            condstore_ || other.condstore_, within_ || other.within_, savedate_ || other.savedate_};
    }

    search_criteria search_criteria::operator!() const {
        return {"NOT (" + text_ + ")", valid_, condstore_, within_, savedate_};
    }

    bool search_criteria::valid() const { return valid_; }
    bool search_criteria::requires_condstore() const { return condstore_; }
    bool search_criteria::requires_within() const { return within_; }
    bool search_criteria::requires_savedate() const { return savedate_; }
    const std::string& search_criteria::str() const { return text_; }
}
