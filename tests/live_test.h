// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#ifndef ASHPRENGER_MAIL_LIVE_TEST_H
#define ASHPRENGER_MAIL_LIVE_TEST_H

#include <cstdint>
#include <optional>
#include <string>

// Where and how the live test connects
struct live_test_config {
    std::string host;
    std::optional<uint16_t> port;
    bool ssl {true};
    // The certificate is not checked in this project (development); a program for the users keeps it true
    bool verify_certificate {false};
    std::string user;
    std::string password;
    // The server is tests/tools/fake_imap_server.py: the tests of its special folders run too (the updates that
    // nobody has asked for, the errors of the server, a lost connection and the reconnection, a long set)
    bool local {false};
};

// Runs the live test of the IMAP client against a real server: every command works with a copy of one message
// in temporary folders, nothing of the mail is changed. `filter` is a part of the name of the tests that must run
// (all of them by default). Returns 0 if no test has failed.
int run_live_test(const live_test_config& config, const std::string& filter = {});

#endif //ASHPRENGER_MAIL_LIVE_TEST_H
