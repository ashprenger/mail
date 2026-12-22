// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_append_tests(suite& s, state& st) {
        s.add("append: a message with flags, date, html and an attachment", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.inbox != nullptr, "no login")) return;
            const std::string append_name = st.work_name + "_ap";
            const auto outgoing = std::make_shared<ashprenger::mail::message>();
            outgoing->from(st.user, "Tester").to(st.user, "Tester").subject("APPEND test").text("The plain text")
                .html("<p>The html</p>").attach("note.txt", "text/plain", "The attached bytes");
            const auto date = std::chrono::sys_seconds(std::chrono::seconds(1797912000));     // 22 Dec 2026
            imap::command::create(st.conn, append_name, imap::status_lambda_t(
                [&, done, append_name, outgoing, date](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::append(st.conn, append_name, *outgoing, {imap::flag::seen}, {}, date, imap::object_lambda_t(
                        [&, done, append_name, outgoing](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& appended_obj) {
                            if (ec) {
                                imap::command::remove(st.conn, append_name, imap::status_lambda_t(
                                    [done, message = describe(ec, m)](const imap::error_code&, const std::string&) { done(fail(message)); }));
                                return;
                            }
                            const auto uid_result = as<imap::uidplus>(appended_obj);
                            if (!uid_result || !uid_result->uid_validity() || !uid_result->appended_uid())
                                return done(fail("APPENDUID is missing"));
                            imap::command::select(st.conn, append_name, imap::object_lambda_t(
                                [&, done, append_name, outgoing](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                    if (ec2) return done(fail(describe(ec2, m2)));
                                    const auto folder = as<imap::objects::folder>(obj);
                                    if (!folder) return done(fail("no folder object"));
                                    imap::command::search(folder, sc::all(), imap::object_lambda_t(
                                        [&, done, append_name, outgoing, folder](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& found) {
                                            if (ec3) return done(fail(describe(ec3, m3)));
                                            const auto uids = found_numbers(found);
                                            if (uids.size() != 1) return done(fail("APPEND did not add one message"));
                                            imap::command::fetch(folder, imap::message_set::uid(uids.front()),
                                                {imap::fetch_item::body, imap::fetch_item::flags}, imap::object_lambda_t(
                                                    [&, done, append_name, outgoing, folder](const imap::error_code& ec4, const std::string& m4, const std::shared_ptr<imap::object>& msgs_obj) {
                                                        std::string problem;
                                                        if (ec4) problem = describe(ec4, m4);
                                                        else {
                                                            const auto list = as<imap::messages>(msgs_obj);
                                                            if (!list || list->size() != 1) problem = "no fetched message";
                                                            else {
                                                                const auto& msg = **list->begin();
                                                                if (!msg.content()) problem = "no parsed content";
                                                                else if (msg.content()->subject() != "APPEND test") problem = "subject differs: " + msg.content()->subject();
                                                                else if (msg.content()->text() != "The plain text") problem = "text differs: " + msg.content()->text();
                                                                else if (msg.content()->html() != "<p>The html</p>") problem = "html differs";
                                                                else if (msg.content()->attachments().size() != 1 || msg.content()->attachments().front().filename != "note.txt"
                                                                    || msg.content()->attachments().front().data != "The attached bytes") problem = "attachment differs";
                                                                else if (!msg.has_flag(imap::flag::seen)) problem = "the \\Seen flag is not set";
                                                            }
                                                        }
                                                        imap::command::examine(st.conn, "INBOX", imap::object_lambda_t(
                                                            [&, done, append_name, problem](const imap::error_code&, const std::string&, const std::shared_ptr<imap::object>&) {
                                                                imap::command::remove(st.conn, append_name, imap::status_lambda_t(
                                                                    [done, append_name, problem](const imap::error_code& ec5, const std::string& m5) {
                                                                        if (!problem.empty()) return done(fail(problem));
                                                                        if (ec5) return done(fail("remove " + append_name + ": " + describe(ec5, m5)));
                                                                        done(pass("APPEND and the parsed body are right"));
                                                                    }));
                                                            }));
                                                    }));
                                        }), imap::numbering::uid);
                                }));
                        }));
                }));
        });

        s.add("catenate: append a message assembled from text parts", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.supports("CATENATE"), "no CATENATE")) return;
            const std::string folder_name = st.work_name + "_cat";
            const std::vector<imap::catenate_part> parts {
                imap::catenate_part::text("From: " + st.user + "\r\nTo: " + st.user + "\r\nSubject: CATENATE test\r\n\r\n"),
                imap::catenate_part::text("The body from CATENATE.\r\n")};
            imap::command::create(st.conn, folder_name, imap::status_lambda_t(
                [&, done, folder_name, parts](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::append(st.conn, folder_name, parts, {imap::flag::seen}, {}, imap::object_lambda_t(
                        [&, done, folder_name](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& appended) {
                            if (ec) return done(fail(describe(ec, m)));
                            const auto uid_result = as<imap::uidplus>(appended);
                            if (!uid_result || !uid_result->appended_uid()) return done(fail("APPENDUID of CATENATE is missing"));
                            imap::command::select(st.conn, folder_name, imap::object_lambda_t(
                                [&, done, folder_name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                    if (ec2) return done(fail(describe(ec2, m2)));
                                    const auto folder = as<imap::objects::folder>(obj);
                                    if (!folder) return done(fail("no folder object"));
                                    imap::command::fetch(folder, imap::message_set::all_uids(), {imap::fetch_item::body, imap::fetch_item::flags}, imap::object_lambda_t(
                                        [&, done, folder_name](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& msgs) {
                                            std::string problem;
                                            if (ec3) problem = describe(ec3, m3);
                                            else {
                                                const auto list = as<imap::messages>(msgs);
                                                if (!list || list->size() != 1) problem = "one message is expected";
                                                else {
                                                    const auto& msg = **list->begin();
                                                    if (!msg.content()) problem = "no parsed content";
                                                    else if (msg.content()->subject() != "CATENATE test") problem = "subject differs";
                                                    else if (msg.content()->text().find("The body from CATENATE.") == std::string::npos) problem = "text differs";
                                                    else if (!msg.has_flag(imap::flag::seen)) problem = "the flag is not set";
                                                }
                                            }
                                            imap::command::examine(st.conn, "INBOX", imap::object_lambda_t(
                                                [&, done, folder_name, problem](const imap::error_code&, const std::string&, const std::shared_ptr<imap::object>&) {
                                                    imap::command::remove(st.conn, folder_name, imap::status_lambda_t(
                                                        [done, problem](const imap::error_code& ec4, const std::string& m4) {
                                                            if (!problem.empty()) return done(fail(problem));
                                                            if (ec4) return done(fail(describe(ec4, m4)));
                                                            done(pass("CATENATE text parts"));
                                                        }));
                                                }));
                                        }));
                                }));
                        }));
                }));
        });
        s.add("catenate: URL parts (local)", [&](const done_t& done) {
            if (!need(done, st.local && st.supports("CATENATE"), "only local or no CATENATE")) return;
            const std::string folder_name = st.work_name + "_cu";
            const std::vector<imap::catenate_part> parts {
                imap::catenate_part::url("http://fake/header"), imap::catenate_part::url("http://fake/body")};
            imap::command::create(st.conn, folder_name, imap::status_lambda_t(
                [&, done, folder_name, parts](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::append(st.conn, folder_name, parts, imap::object_lambda_t(
                        [&, done, folder_name](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>&) {
                            if (ec) return done(fail(describe(ec, m)));
                            imap::command::status(st.conn, folder_name, {imap::status_item::messages}, imap::object_lambda_t(
                                [&, done, folder_name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                    const auto status = as<imap::folder_status>(obj);
                                    if (ec2 || !status || status->value(imap::status_item::messages) != 1) return done(fail(ec2 ? describe(ec2, m2) : "not one message"));
                                    imap::command::remove(st.conn, folder_name, imap::status_lambda_t(
                                        [done](const imap::error_code& ec3, const std::string& m3) {
                                            done(ec3 ? fail(describe(ec3, m3)) : pass("CATENATE URL parts"));
                                        }));
                                }));
                        }));
                }));
        });
        s.add("multiappend: two messages with their own flags", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.supports("MULTIAPPEND"), "no MULTIAPPEND")) return;
            const std::string folder_name = st.work_name + "_multi";
            std::vector<imap::append_item> items(2);
            items[0].mail.from(st.user, "Tester").to(st.user, "Tester").subject("Multi one").text("The first multi message.");
            items[0].flags = {imap::flag::seen};
            items[1].mail.from(st.user, "Tester").to(st.user, "Tester").subject("Multi two").text("The second multi message.");
            items[1].flags = {imap::flag::flagged};
            imap::command::create(st.conn, folder_name, imap::status_lambda_t(
                [&, done, folder_name, items](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::append(st.conn, folder_name, items, imap::object_lambda_t(
                        [&, done, folder_name](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& appended) {
                            if (ec) return done(fail(describe(ec, m)));
                            const auto uid_result = as<imap::uidplus>(appended);
                            if (!uid_result || !uid_result->uid_validity() || !uid_result->appended_uids() || uid_result->appended_uids()->text().empty())
                                return done(fail("APPENDUID of MULTIAPPEND is missing"));
                            imap::command::select(st.conn, folder_name, imap::object_lambda_t(
                                [&, done, folder_name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                    if (ec2) return done(fail(describe(ec2, m2)));
                                    const auto folder = as<imap::objects::folder>(obj);
                                    if (!folder) return done(fail("no folder object"));
                                    imap::command::fetch(folder, imap::message_set::all_uids(), {imap::fetch_item::body, imap::fetch_item::flags}, imap::object_lambda_t(
                                        [&, done, folder_name](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& msgs) {
                                            std::string problem;
                                            if (ec3) problem = describe(ec3, m3);
                                            else {
                                                const auto list = as<imap::messages>(msgs);
                                                if (!list || list->size() != 2) problem = "two messages are expected";
                                                else {
                                                    bool one = false, two = false, flags = true;
                                                    for (const auto& msg : *list) {
                                                        if (!msg->content()) { problem = "no parsed content"; break; }
                                                        if (msg->content()->subject() == "Multi one") { one = true; flags = flags && msg->has_flag(imap::flag::seen); }
                                                        if (msg->content()->subject() == "Multi two") { two = true; flags = flags && msg->has_flag(imap::flag::flagged); }
                                                    }
                                                    if (problem.empty() && (!one || !two)) problem = "the subjects differ";
                                                    if (problem.empty() && !flags) problem = "the per-message flags are wrong";
                                                }
                                            }
                                            imap::command::examine(st.conn, "INBOX", imap::object_lambda_t(
                                                [&, done, folder_name, problem](const imap::error_code&, const std::string&, const std::shared_ptr<imap::object>&) {
                                                    imap::command::remove(st.conn, folder_name, imap::status_lambda_t(
                                                        [done, problem](const imap::error_code& ec4, const std::string& m4) {
                                                            if (!problem.empty()) return done(fail(problem));
                                                            if (ec4) return done(fail(describe(ec4, m4)));
                                                            done(pass("MULTIAPPEND"));
                                                        }));
                                                }));
                                        }));
                                }));
                        }));
                }));
        });

    }
}
