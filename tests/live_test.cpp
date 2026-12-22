// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// A live test of the IMAP client: it connects to a real server and runs every command, see live_test.h.
//
// The mail of the account is not changed: the commands that change something work with copies of one message in
// two temporary folders "imaptest_<time>", and the folders are deleted at the end. Nothing is sent or removed
// in INBOX.

#include "live_test_support.h"
#include <thread>

namespace live_imap_test {
    void add_tests(suite& s, state& st) {
        add_session_folder_tests(s, st);
        add_search_fetch_tests(s, st);
        add_mailbox_changes_tests(s, st);
        add_append_tests(s, st);
        add_extension_tests(s, st);
        add_sync_tests(s, st);
        add_cleanup_tests(s, st);
    }
}

int run_live_test(const live_test_config& config, const std::string& filter) {
    using namespace live_imap_test;
    asio::io_context io;       // it must outlive the state: the socket of the connection is destroyed with the state
    state st;
    st.user = config.user;
    st.password = config.password;
    st.local = config.local;
    st.host = config.host;
    st.port = config.port.value_or(config.ssl ? 993 : 143);
    st.io = &io;

    const auto stamp = std::to_string(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    st.work_name = "imaptest_" + stamp;
    st.other_name = "imaptest_" + stamp + "_2";

    st.conn = imap::connection::create(io, config.host, config.port, config.ssl, config.verify_certificate);
    if (std::getenv("MAIL_DEBUG")) st.conn->debug(true);

    suite tests(io, filter, {"connect", "login", "capability"});
    add_tests(tests, st);
    std::cout << "IMAP live test of " << config.host << "\n" << std::endl;
    tests.start();

    unsigned threads = 1;
    if (const char* env = std::getenv("MAIL_LIVE_TEST_THREADS")) {
        try { threads = static_cast<unsigned>(std::clamp<unsigned long>(std::stoul(env), 1UL, 16UL)); } catch (...) { threads = 1; }
    }
    std::vector<std::thread> workers;
    for (unsigned i = 1; i < threads; ++i) workers.emplace_back([&io] { io.run(); });
    io.run();
    for (auto& worker : workers) worker.join();
    return tests.failed() ? 1 : 0;
}
