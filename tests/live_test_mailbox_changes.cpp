// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_mailbox_changes_tests(suite& s, state& st) {
        // ------------------------------------------------------------ the changes, with a copy in a temporary folder
        s.add("copy a message to the work folder", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::command::copy(st.inbox, imap::message_set::uid(st.uids.back()), st.work_name, result_of(done, [&](const auto& obj) {
                if (!st.supports("UIDPLUS")) return pass();
                const auto result = as<imap::uidplus>(obj);
                if (!result || !result->uid_validity() || !result->source_uids() || !result->destination_uids())
                    return fail("COPYUID is missing");
                return pass("source " + result->source_uids()->text() + ", destination " + result->destination_uids()->text());
            }));
        });
        s.add("select the work folder", [&](const done_t& done) {
            if (!need(done, st.logged_in && !st.uids.empty(), "no message was copied")) return;
            imap::command::select(st.conn, st.work_name, result_of(done, [&](const auto& obj) {
                st.work = as<imap::objects::folder>(obj);
                if (!st.work) return fail("no folder object");
                if (st.work->read_only()) return fail("the folder is read only");
                return st.work->exist() == 1 ? pass() : fail(std::to_string(st.work->exist()) + " messages instead of 1");
            }));
        });
        s.add("search the copy", [&](const done_t& done) {
            if (!need(done, st.work != nullptr, "no work folder")) return;
            imap::command::search(st.work, sc::all(), result_of(done, [&](const auto& obj) {
                const auto numbers = found_numbers(obj);
                if (numbers.size() != 1) return fail(std::to_string(numbers.size()) + " messages instead of 1");
                st.work_uid = numbers.front();
                return pass("uid " + std::to_string(st.work_uid));
            }));
        });
        const auto flags_of = [&st](const std::function<outcome(const imap::message&)>& check, const done_t& done) {
            imap::command::fetch(st.work, imap::message_set::uid(st.work_uid), {imap::fetch_item::flags}, result_of(done, [check](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                return list && list->size() == 1 ? check(**list->begin()) : fail("no message");
            }));
        };
        s.add("store: add flags", [&, flags_of](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::store(st.work, imap::message_set::uid(st.work_uid), imap::store_mode::add, {imap::flag::flagged, imap::flag::seen}, {},
                imap::status_lambda_t([=](const imap::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    flags_of([](const imap::message& m) { return m.has_flag(imap::flag::flagged) && m.has_flag(imap::flag::seen) ? pass() : fail("the flags are not set"); }, done);
                }));
        });
        s.add("store: remove a flag", [&, flags_of](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::store(st.work, imap::message_set::uid(st.work_uid), imap::store_mode::remove, {imap::flag::flagged}, {},
                imap::status_lambda_t([=](const imap::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    flags_of([](const imap::message& m) { return !m.has_flag(imap::flag::flagged) && m.has_flag(imap::flag::seen) ? pass() : fail("the flag is not removed"); }, done);
                }));
        });
        s.add("store: replace flags", [&, flags_of](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::store(st.work, imap::message_set::uid(st.work_uid), imap::store_mode::replace, {imap::flag::answered}, {},
                imap::status_lambda_t([=](const imap::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    flags_of([](const imap::message& m) { return m.has_flag(imap::flag::answered) && !m.has_flag(imap::flag::seen) ? pass() : fail("the flags are not replaced"); }, done);
                }));
        });
        s.add("search by the flag", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::search(st.work, sc::with_flag(imap::flag::answered), result_of(done, [](const auto& obj) { return found_size(obj) == 1 ? pass() : fail("the message is not found by the flag"); }));
        });
        s.add("store with no flags is refused", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::store(st.work, imap::message_set::uid(st.work_uid), imap::store_mode::add, {}, {}, error_of(done, errc::invalid_argument));
        });
        s.add("auto switching of the folders", [&](const done_t& done) {
            if (!need(done, st.work != nullptr && st.inbox != nullptr, "no folders")) return;
            imap::command::search(st.inbox, sc::all(), imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& in) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::search(st.work, sc::all(), imap::object_lambda_t([&, done, in](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& wk) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    done(found_size(in) >= st.uids.size() && found_size(wk) == 1 ? pass() : fail("the answers are wrong: " + std::to_string(found_size(in)) + ", " + std::to_string(found_size(wk))));
                }));
            }));
        });
        s.add("create the second folder", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::create(st.conn, st.other_name, result_of(done));
        });
        s.add("move the message", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0 && st.supports("MOVE"), "no copy or no MOVE")) return;
            imap::command::move(st.work, imap::message_set::uid(st.work_uid), st.other_name, imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& moved) {
                if (ec) return done(fail(describe(ec, message)));
                if (st.supports("UIDPLUS")) {
                    const auto result = as<imap::uidplus>(moved);
                    if (!result || !result->source_uids() || !result->destination_uids()) return done(fail("COPYUID of MOVE is missing"));
                }
                imap::command::status(st.conn, st.work_name, {imap::status_item::messages}, imap::object_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& obj) {
                    const auto status = as<imap::folder_status>(obj);
                    if (ec2 || !status) return done(fail(ec2 ? describe(ec2, message2) : "no folder_status object"));
                    done(status->value(imap::status_item::messages) == 0 ? pass() : fail("the message is still in the first folder"));
                }));
            }));
        });
        s.add("copy to the second folder", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0 && !st.supports("MOVE"), "MOVE did that")) return;
            imap::command::copy(st.work, imap::message_set::uid(st.work_uid), st.other_name, result_of(done));
        });
        s.add("select the second folder", [&](const done_t& done) {
            if (!need(done, st.work_uid != 0, "no copy")) return;
            imap::command::select(st.conn, st.other_name, result_of(done, [&](const auto& obj) {
                st.other = as<imap::objects::folder>(obj);
                if (!st.other) return fail("no folder object");
                return st.other->exist() >= 1 ? pass() : fail("the message is not in the second folder");
            }));
        });
        s.add("expunge", [&](const done_t& done) {
            if (!need(done, st.other != nullptr, "no second folder")) return;
            imap::command::store(st.other, imap::message_set::all_uids(), imap::store_mode::add, {imap::flag::deleted}, {}, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::expunge(st.other, imap::status_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    done(st.other->exist() == 0 ? pass() : fail("the folder counts " + std::to_string(st.other->exist()) + " messages after the removal"));
                }));
            }));
        });
        s.add("uid expunge", [&](const done_t& done) {
            if (!need(done, st.other != nullptr && st.supports("UIDPLUS"), "no UIDPLUS")) return;
            imap::command::copy(st.inbox, imap::message_set::uid(st.uids.back()), st.other_name, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::search(st.other, sc::all(), imap::object_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& obj) {
                    const auto numbers = found_numbers(obj);
                    if (ec2 || numbers.size() != 1) return done(fail(ec2 ? describe(ec2, message2) : "the copy is not found"));
                    const auto set = imap::message_set::uid(numbers.front());
                    imap::command::store(st.other, set, imap::store_mode::add, {imap::flag::deleted}, {}, imap::status_lambda_t([&, done, set](const imap::error_code& ec3, const std::string& message3) {
                        if (ec3) return done(fail(describe(ec3, message3)));
                        imap::command::expunge(st.other, set, imap::status_lambda_t([&, done](const imap::error_code& ec4, const std::string& message4) {
                            if (ec4) return done(fail(describe(ec4, message4)));
                            done(st.other->exist() == 0 ? pass() : fail("the folder counts " + std::to_string(st.other->exist()) + " messages after the removal"));
                        }));
                    }));
                }));
            }));
        });
        s.add("expunge with numbers is refused", [&](const done_t& done) {
            if (!need(done, st.other != nullptr, "no second folder")) return;
            imap::command::expunge(st.other, imap::message_set::sequence(1), error_of(done, errc::invalid_argument));
        });
        s.add("unselect keeps the folder valid", [&](const done_t& done) {
            if (!need(done, st.work != nullptr && st.supports("UNSELECT"), "no UNSELECT")) return;
            imap::command::select(st.conn, st.work_name, imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>&) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::unselect(st.work, imap::status_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    if (st.work->invalid()) return done(fail("the folder is invalid after UNSELECT"));
                    imap::command::status(st.conn, st.work_name, {imap::status_item::messages}, result_of(done)); // and the session still works
                }));
            }));
        });
        s.add("a command on an unselected folder selects it", [&](const done_t& done) {
            if (!need(done, st.work != nullptr && !st.work->invalid(), "no valid folder")) return;
            imap::command::search(st.work, sc::all(), result_of(done, [](const auto& obj) { return as<imap::found>(obj) ? pass() : fail("no found object"); }));
        });
        s.add("close invalidates the folder", [&](const done_t& done) {
            if (!need(done, st.other != nullptr, "no second folder")) return;
            imap::command::close(st.other, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                done(st.other->invalid() ? pass() : fail("the folder is still valid"));
            }));
        });
        s.add("a command on a closed folder is refused", [&](const done_t& done) {
            if (!need(done, st.other != nullptr, "no second folder")) return;
            imap::command::search(st.other, sc::all(), error_of(done, errc::folder_closed));
        });
        s.add("select of a missing folder is refused", [&](const done_t& done) {
            imap::command::select(st.conn, st.work_name + "_missing", error_of(done));
        });
        s.add("the session works after a refused select", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            imap::command::search(st.inbox, sc::all(), result_of(done, [](const auto& obj) { return as<imap::found>(obj) ? pass() : fail("no found object"); }));
        });
        s.add("select with a line break is refused", [&](const done_t& done) {
            imap::command::select(st.conn, "bad\r\nname", error_of(done, errc::invalid_argument));
        });

    }
}
