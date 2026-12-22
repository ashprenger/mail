// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_search_fetch_tests(suite& s, state& st) {
        // ------------------------------------------------------------ the messages of INBOX (read only)
        s.add("examine INBOX", [&](const done_t& done) {
            imap::command::examine(st.conn, "INBOX", result_of(done, [&](const auto& obj) {
                st.inbox = as<imap::objects::folder>(obj);
                if (!st.inbox) return fail("no folder object");
                if (!st.inbox->read_only()) return fail("the folder is not read only");
                return pass(std::to_string(st.inbox->exist()) + " messages, uidvalidity " + std::to_string(st.inbox->uid_validity()));
            }));
        });
        s.add("search all", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::search(st.inbox, sc::all(), result_of(done, [&](const auto& obj) {
                st.uids = found_numbers(obj);
                return found_size(obj) == st.inbox->exist() ? pass(std::to_string(st.uids.size()) + " UIDs") : fail("the count differs from the count of the folder: " + std::to_string(found_size(obj)));
            }));
        });
        s.add("esearch: min, max, all and count", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("ESEARCH"), "INBOX is empty or no ESEARCH")) return;
            const imap::search::returns_t returns = {imap::search::ret::min, imap::search::ret::max,
                imap::search::ret::all, imap::search::ret::count};
            imap::command::search(st.inbox, sc::all(), returns, result_of(done, [&](const auto& obj) {
                const auto result = as<imap::found>(obj);
                if (!result) return fail("no found object");
                if (!result->tag() || result->tag()->empty()) return fail("no tag of ESEARCH");
                if (!result->is_uid()) return fail("UID is not marked in ESEARCH");
                const auto low = *std::min_element(st.uids.begin(), st.uids.end());
                const auto high = *std::max_element(st.uids.begin(), st.uids.end());
                if (result->min() != low || result->max() != high) return fail("MIN or MAX is wrong");
                if (result->count() != st.uids.size()) return fail("COUNT is " + std::to_string(result->count().value_or(0)) + " instead of " + std::to_string(st.uids.size()));
                if (result->size() != st.uids.size()) return fail("ALL has a wrong size");
                return pass("tag " + *result->tag() + ", count " + std::to_string(*result->count()));
            }), imap::numbering::uid);
        });
        s.add("searchres: save and search with $", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("SEARCHRES"), "INBOX is empty or no SEARCHRES")) return;
            const imap::search::returns_t save = {imap::search::ret::save, imap::search::ret::count};
            imap::command::search(st.inbox, sc::all(), save, imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
                if (ec) return done(fail(describe(ec, message)));
                const auto saved = as<imap::found>(obj);
                if (!saved || saved->count() != st.uids.size()) return done(fail("the saved result has a wrong COUNT"));
                const imap::search::returns_t all = {imap::search::ret::all, imap::search::ret::count};
                imap::command::search(st.inbox, sc::saved(), all, result_of(done, [&](const auto& second) {
                    const auto result = as<imap::found>(second);
                    if (!result) return fail("no found object for $");
                    if (result->size() != st.uids.size() || found_numbers(second) != st.uids) return fail("$ has not found the saved messages");
                    return pass(std::to_string(result->size()) + " messages from $");
                }), imap::numbering::uid);
            }), imap::numbering::uid);
        });
        s.add("esearch: partial", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.uids.size() >= 2 && st.supports("PARTIAL"), "INBOX is too small or no PARTIAL")) return;
            const imap::search::returns_t returns = {imap::search::ret::partial, imap::search::ret::count};
            imap::command::search(st.inbox, sc::all(), returns, result_of(done, [&](const auto& obj) {
                const auto result = as<imap::found>(obj);
                if (!result) return fail("no found object");
                if (result->partials().size() != 1) return fail("no PARTIAL slice");
                const auto& slice = result->partials().front();
                if (slice.first != 1 || slice.last != 2) return fail("the PARTIAL range is wrong");
                if (result->size() != 2 || found_numbers(obj) != std::vector<uint64_t>(st.uids.begin(), st.uids.begin() + 2))
                    return fail("the PARTIAL messages are wrong");
                return pass("2 of " + std::to_string(result->count().value_or(0)));
            }), imap::numbering::uid, imap::search::partial_range{1, 2});
        });
        s.add("esearch: partial without the return option is refused", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::search(st.inbox, sc::all(), {imap::search::ret::count}, error_of(done, errc::invalid_argument),
                imap::numbering::uid, imap::search::partial_range{1, 2});
        });
        s.add("list-status: status of the listed folders", [&](const done_t& done) {
            if (!need(done, st.supports("LIST-STATUS") && st.inbox != nullptr, "no LIST-STATUS or INBOX is not examined")) return;
            imap::command::list(st.conn, "*", {}, {imap::list::ret::status}, {imap::status_item::messages, imap::status_item::unseen},
                result_of(done, [&](const auto& obj) {
                    const auto root = as<imap::folder_node>(obj);
                    if (!root) return fail("no folder root");
                    for (const auto& node : *root) {
                        if (node->name() != "INBOX") continue;
                        if (!node->status()) return fail("INBOX has no status");
                        const auto messages = node->status()->value(imap::status_item::messages);
                        if (!messages || *messages != st.inbox->exist())
                            return fail("MESSAGES is wrong: " + std::to_string(messages.value_or(0)) + " instead of " + std::to_string(st.inbox->exist()));
                        if (!node->status()->value(imap::status_item::unseen)) return fail("UNSEEN is missing");
                        return pass(std::to_string(*messages) + " messages in INBOX");
                    }
                    return fail("INBOX is not in the list");
                }));
        });
        s.add("list-status: no status items is refused", [&](const done_t& done) {
            imap::command::list(st.conn, "*", {}, {imap::list::ret::status}, {}, error_of(done, errc::invalid_argument));
        });
        s.add("search seen + unseen = all", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::search(st.inbox, sc::with_flag(imap::flag::seen), imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& seen) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::search(st.inbox, sc::without_flag(imap::flag::seen), imap::object_lambda_t([&, done, seen](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& unseen) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    const auto sum = found_size(seen) + found_size(unseen);
                    done(sum == st.uids.size() ? pass() : fail(std::to_string(sum) + " instead of " + std::to_string(st.uids.size())));
                }));
            }));
        });
        s.add("search with combined criteria", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const std::chrono::year_month_day since{std::chrono::year(2000), std::chrono::month(1), std::chrono::day(1)};
            const auto criteria = (sc::received_since(since) && !sc::with_flag(imap::flag::deleted)) && (sc::larger(0) || sc::text("a")) && sc::uid_range(1, 4000000000ULL);
            imap::command::search(st.inbox, criteria, result_of(done, [](const auto& obj) { return as<imap::found>(obj) ? pass(std::to_string(found_size(obj)) + " found") : fail("no found object"); }));
        });
        s.add("search by sequence numbers", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::command::search(st.inbox, sc::all(), result_of(done, [&](const auto& obj) { return found_size(obj) == st.uids.size() ? pass() : fail("the count differs"); }), imap::numbering::sequence);
        });
        s.add("search with a line break in the text (sent as a literal)", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::search(st.inbox, sc::subject("a\r\nb"), result_of(done));
        });
        s.add("fetch the last messages", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            const auto count = std::min<std::size_t>(3, st.uids.size());
            const std::vector<uint64_t> picked(st.uids.end() - static_cast<std::ptrdiff_t>(count), st.uids.end());
            imap::command::fetch(st.inbox, imap::message_set::uids(picked), {}, result_of(done, [picked](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list) return fail("no messages object");
                if (list->size() != picked.size()) return fail(std::to_string(list->size()) + " messages instead of " + std::to_string(picked.size()));
                for (const auto& item : *list)
                    if (!item->uid() || !item->size() || !item->internal_date()) return fail("a message has no uid, size or date");
                const auto& first = *list->begin();
                return pass("subject: " + first->subject().value_or("(none)") + ", " + std::to_string(first->attachments().size()) + " attachments");
            }));
        });
        s.add("fetch by number", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::command::fetch(st.inbox, imap::message_set::sequence(1), {imap::fetch_item::flags, imap::fetch_item::envelope}, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                return list && list->size() == 1 && (*list->begin())->number() == 1 ? pass() : fail("not one message with the number 1");
            }));
        });
        s.add("fetch: header fields and a partial TEXT section", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            std::vector<imap::fetch_section> sections(2);
            sections[0].region = imap::fetch_region::header_fields;
            sections[0].fields = {"Subject", "From"};
            sections[1].region = imap::fetch_region::text;
            sections[1].origin = 0;
            sections[1].count = 4;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.back()), {}, sections, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->size() != 1) return fail("no message");
                const auto& m = **list->begin();
                if (m.sections().size() != 2) return fail(std::to_string(m.sections().size()) + " sections");
                const auto& header = m.sections()[0];
                if (!header.data || header.data->find(':') == std::string::npos) return fail("no header fields");
                const auto& text = m.sections()[1];
                if (!text.origin || *text.origin != 0u || !text.data || text.data->size() > 4)
                    return fail("partial TEXT is wrong");
                return pass("header fields and " + std::to_string(text.data->size()) + " bytes of TEXT");
            }));
        });
        s.add("fetch: the whole message is parsed", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.back()), {imap::fetch_item::body}, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->size() != 1) return fail("no message");
                const auto& m = **list->begin();
                if (!m.body() || !m.content()) return fail("no parsed content");
                const auto& content = *m.content();
                if (content.text().empty() && content.html().empty() && content.attachments().empty())
                    return fail("the parsed message has no text, html or attachments");
                return pass(std::to_string(content.text().size()) + " text, " + std::to_string(content.html().size())
                    + " html, " + std::to_string(content.attachments().size()) + " attachments");
            }));
        });
        s.add("fetch with a mixed set is refused", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(1) | imap::message_set::sequence(1), {}, error_of(done, errc::invalid_argument));
        });
        s.add("sort", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("SORT"), "no SORT")) return;
            imap::command::sort(st.inbox, {{imap::sort_key::date, true, {}, {}}, {imap::sort_key::subject, false, {}, {}}}, sc::all(), result_of(done, [&](const auto& obj) {
                return found_size(obj) == st.uids.size() ? pass() : fail("the count differs");
            }));
        });
        s.add("thread", [&](const done_t& done) {
            const bool references = st.supports("THREAD=REFERENCES");
            if (!need(done, st.inbox != nullptr && (references || st.supports("THREAD=ORDEREDSUBJECT")), "no THREAD")) return;
            imap::command::thread(st.inbox, references ? imap::thread_algorithm::references : imap::thread_algorithm::ordered_subject, sc::all(),
                result_of(done, [](const auto& obj) { const auto t = as<imap::threads>(obj); return t ? pass(std::to_string(t->size()) + " conversations") : fail("no threads object"); }));
        });
        s.add("check", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::check(st.inbox, result_of(done));
        });
        s.add("store in a read only folder does not change the flags", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            const auto uid = st.uids.back();
            imap::command::fetch(st.inbox, imap::message_set::uid(uid), {imap::fetch_item::flags}, imap::object_lambda_t(
                [&, done, uid](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, message)));
                    const auto before = as<imap::messages>(obj);
                    if (!before || before->size() != 1) return done(fail("no message before STORE"));
                    const bool flagged = (*before->begin())->has_flag(imap::flag::flagged);
                    imap::command::store(st.inbox, imap::message_set::uid(uid), imap::store_mode::add, {imap::flag::flagged}, {},
                        imap::status_lambda_t([&, done, uid, flagged](const imap::error_code& ec2, const std::string& message2) {
                            if (ec2) return done(pass(message2));     // a server that follows RFC 3501 refuses STORE
                            // Dovecot answers OK to STORE after EXAMINE but leaves the flags as they were
                            imap::command::fetch(st.inbox, imap::message_set::uid(uid), {imap::fetch_item::flags}, imap::object_lambda_t(
                                [done, flagged](const imap::error_code& ec3, const std::string& message3, const std::shared_ptr<imap::object>& after_obj) {
                                    if (ec3) return done(fail(describe(ec3, message3)));
                                    const auto after = as<imap::messages>(after_obj);
                                    if (!after || after->size() != 1) return done(fail("no message after STORE"));
                                    if ((*after->begin())->has_flag(imap::flag::flagged) != flagged)
                                        return done(fail("the flags have been changed in a read-only folder"));
                                    return done(pass("the server has accepted STORE and ignored it"));
                                }));
                        }));
                }));
        });

    }
}
