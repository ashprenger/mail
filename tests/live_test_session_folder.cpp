// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_session_folder_tests(suite& s, state& st) {


        // ------------------------------------------------------------ the session
        s.add("connect", [&](const done_t& done) {
            st.conn->async_connect([done](const imap::error_code& ec, const std::string&) { done(ec ? fail(ec.message()) : pass()); });
        });
        s.add("login", [&](const done_t& done) {
            imap::command::login(st.conn, st.user, st.password, result_of(done, [&](const auto&) { st.logged_in = true; return pass(); }));
        });
        s.add("login again is refused", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::login(st.conn, st.user, st.password, error_of(done, errc::already_logged_in));
        });
        s.add("authenticate after login is refused", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::authenticate_plain(st.conn, st.user, st.password, error_of(done, errc::already_logged_in));
        });
        s.add("capability", [&](const done_t& done) {
            imap::command::capability(st.conn, result_of(done, [&](const auto& obj) {
                st.caps = as<imap::objects::capability>(obj);
                if (!st.caps) return fail("no capability object");
                return pass(st.caps->standard() + ", " + std::to_string(st.caps->size()) + " capabilities");
            }));
        });
        s.add("noop (status callback)", [&](const done_t& done) {
            imap::command::noop(st.conn, imap::status_lambda_t([done](const imap::error_code& ec, const std::string& message) {
                done(ec ? fail(describe(ec, message)) : pass());
            }));
        });
        s.add("id (json callback)", [&](const done_t& done) {
            if (!need(done, st.supports("ID"), "no ID")) return;
            imap::command::id(st.conn, {{imap::id_field::name, "imap-live-test"}, {imap::id_field::version, "1"}},
                imap::json_lambda_t([done](const imap::error_code& ec, const std::string& message, ashprenger::json::object json) {
                    if (ec) return done(fail(describe(ec, message)));
                    done(json.as_string().find("ID") == std::string::npos ? fail("no ID in the json") : pass(json.as_string()));
                }));
        });
        s.add("id without fields", [&](const done_t& done) {
            if (!need(done, st.supports("ID"), "no ID")) return;
            imap::command::id(st.conn, result_of(done, [](const auto& obj) { return as<imap::id>(obj) ? pass() : fail("no id object"); }));
        });
        s.add("namespaces", [&](const done_t& done) {
            if (!need(done, st.supports("NAMESPACE"), "no NAMESPACE")) return;
            imap::command::namespaces(st.conn, result_of(done, [](const auto& obj) {
                const auto result = as<imap::namespaces>(obj);
                if (!result) return fail("no namespaces object");
                return result->personal().empty() ? fail("no personal namespace") : pass("personal prefix \"" + result->personal().front().prefix + "\"");
            }));
        });

        // ENABLE is allowed only while no folder is selected (RFC 5161)
        s.add("enable", [&](const done_t& done) {
            if (!need(done, st.supports("ENABLE") && st.supports("UTF8=ACCEPT"), "no ENABLE or UTF8=ACCEPT")) return;
            imap::command::enable(st.conn, std::vector<std::string>{"UTF8=ACCEPT"}, imap::json_lambda_t([done](const imap::error_code& ec, const std::string& message, ashprenger::json::object json) {
                done(ec ? fail(describe(ec, message)) : json.as_string().find("UTF8=ACCEPT") != std::string::npos ? pass() : fail("not enabled: " + json.as_string()));
            }));
        });

        // ------------------------------------------------------------ the folders
        s.add("list *", [&](const done_t& done) {
            imap::command::list(st.conn, "*", result_of(done, [](const auto& obj) {
                const auto list = as<imap::folder_node>(obj);
                if (!list) return fail("no folder_root object");
                return has_folder(obj, "INBOX") ? pass(std::to_string(list->size()) + " folders") : fail("INBOX is not in the list");
            }));
        });
        s.add("list %", [&](const done_t& done) {
            imap::command::list(st.conn, "%", result_of(done, [](const auto& obj) { return has_folder(obj, "INBOX") ? pass() : fail("INBOX is not in the list"); }));
        });
        s.add("list with options", [&](const done_t& done) {
            if (!need(done, st.supports("LIST-EXTENDED"), "no LIST-EXTENDED")) return;
            imap::command::list(st.conn, "*", {imap::list::opt::subscribed}, {imap::list::ret::children, imap::list::ret::special_use},
                result_of(done, [](const auto& obj) { return as<imap::folder_node>(obj) ? pass() : fail("no folder_root object"); }));
        });
        s.add("status of INBOX", [&](const done_t& done) {
            imap::command::status(st.conn, "INBOX", {imap::status_item::messages, imap::status_item::uid_next, imap::status_item::uid_validity, imap::status_item::unseen},
                result_of(done, [](const auto& obj) {
                    const auto status = as<imap::folder_status>(obj);
                    if (!status) return fail("no folder_status object");
                    if (!status->value(imap::status_item::messages) || !status->value(imap::status_item::uid_next)) return fail("items are missing");
                    return pass(std::to_string(*status->value(imap::status_item::messages)) + " messages");
                }));
        });
        s.add("create a folder", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::create(st.conn, st.work_name, result_of(done));
        });
        s.add("create the same folder is refused", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::create(st.conn, st.work_name, error_of(done));
        });
        s.add("create a folder with a line break is refused", [&](const done_t& done) {
            imap::command::create(st.conn, "bad\r\nname", error_of(done, errc::invalid_argument));
        });
        s.add("the folder is in the list", [&](const done_t& done) {
            imap::command::list(st.conn, st.work_name, result_of(done, [&](const auto& obj) { return has_folder(obj, st.work_name) ? pass() : fail("the folder is not listed"); }));
        });
        s.add("subscribe", [&](const done_t& done) {
            imap::command::subscribe(st.conn, st.work_name, result_of(done));
        });
        s.add("lsub", [&](const done_t& done) {
            if (!need(done, st.caps && st.caps->standard() == "IMAP4rev1", "only for IMAP4rev1")) return;
            imap::command::lsub(st.conn, "*", result_of(done, [&](const auto& obj) { return has_folder(obj, st.work_name) ? pass() : fail("the subscribed folder is not listed"); }));
        });
        s.add("unsubscribe", [&](const done_t& done) {
            imap::command::unsubscribe(st.conn, st.work_name, result_of(done));
        });
        s.add("rename a folder", [&](const done_t& done) {
            const auto renamed = st.work_name + "_r";
            imap::command::rename(st.conn, st.work_name, renamed, result_of(done, [&, renamed](const auto&) { st.work_name = renamed; return pass(); }));
        });
        s.add("the old name is gone", [&](const done_t& done) {
            imap::command::list(st.conn, "*", result_of(done, [&](const auto& obj) {
                return has_folder(obj, st.work_name) && !has_folder(obj, st.work_name.substr(0, st.work_name.size() - 2)) ? pass() : fail("the list is wrong after the renaming");
            }));
        });

        // ------------------------------------------------------------ quota, rights, notes
        s.add("quota", [&](const done_t& done) {
            if (!need(done, st.supports("QUOTA"), "no QUOTA")) return;
            imap::command::get_quota(st.conn, "", result_of(done, [](const auto& obj) {
                const auto quota = as<imap::quota>(obj);
                return quota ? pass(std::to_string(quota->size()) + " limits") : fail("no quota object");
            }));
        });
        s.add("quota of a folder", [&](const done_t& done) {
            if (!need(done, st.supports("QUOTA"), "no QUOTA")) return;
            imap::command::get_quota_of_folder(st.conn, "INBOX", result_of(done, [](const auto& obj) { return as<imap::quota>(obj) ? pass() : fail("no quota object"); }));
        });
        s.add("my rights", [&](const done_t& done) {
            if (!need(done, st.supports("ACL"), "no ACL")) return;
            imap::command::my_rights(st.conn, st.work_name, result_of(done, [](const auto& obj) {
                const auto rights = as<imap::my_rights>(obj);
                return rights && rights->contains(imap::right::read) ? pass() : fail("no rights to read");
            }));
        });
        s.add("acl: set, get, delete", [&](const done_t& done) {
            if (!need(done, st.supports("ACL"), "no ACL")) return;
            imap::command::set_acl(st.conn, st.work_name, "anyone", imap::store_mode::add, {imap::right::lookup},
                imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    imap::command::get_acl(st.conn, st.work_name, imap::object_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& obj) {
                        const auto acl = as<imap::acl>(obj);
                        if (ec2 || !acl || !acl->contains("anyone")) return done(fail(ec2 ? describe(ec2, message2) : "the right is not in the list"));
                        imap::command::delete_acl(st.conn, st.work_name, "anyone", result_of(done));
                    }));
                }));
        });
        s.add("metadata: set, get, remove", [&](const done_t& done) {
            if (!need(done, st.supports("METADATA"), "no METADATA")) return;
            imap::command::set_metadata(st.conn, st.work_name, "/private/comment", std::string("imap live test"),
                imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    imap::command::get_metadata(st.conn, st.work_name, {"/private/comment"}, imap::object_lambda_t([&, done](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& obj) {
                        const auto notes = as<imap::metadata>(obj);
                        if (ec2 || !notes || notes->value("/private/comment") != "imap live test") return done(fail(ec2 ? describe(ec2, message2) : "the note is not what was set"));
                        imap::command::set_metadata(st.conn, st.work_name, "/private/comment", std::nullopt, result_of(done));
                    }));
                }));
        });

    }
}
