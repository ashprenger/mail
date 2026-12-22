// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_cleanup_tests(suite& s, state& st) {
        s.add("delete the temporary folders", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            // INBOX is selected first, a selected folder cannot be deleted on some servers
            imap::command::examine(st.conn, "INBOX", imap::object_lambda_t([&, done](const imap::error_code&, const std::string&, const std::shared_ptr<imap::object>&) {
                imap::command::remove(st.conn, st.other_name, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                    imap::command::remove(st.conn, st.work_name, imap::status_lambda_t([&, done, first = ec ? describe(ec, message) : std::string()](const imap::error_code& ec2, const std::string& message2) {
                        // the second folder may not exist, if the test was stopped before it was made
                        done(ec2 ? fail("the work folder is not deleted: " + describe(ec2, message2)) : first.empty() ? pass() : pass("the second folder: " + first));
                    }));
                }));
            }));
        });
        s.add("the temporary folders are gone", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::list(st.conn, "imaptest_*", result_of(done, [&](const auto& obj) {
                return has_folder(obj, st.work_name) || has_folder(obj, st.other_name) ? fail("a temporary folder remains: delete it by hand") : pass();
            }));
        });
        if (st.local) add_local_tests(s, st);
        s.add("logout", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::command::logout(st.conn, result_of(done));
        });
    }
}
