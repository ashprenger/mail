// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#ifndef ASHPRENGER_MAIL_SMTP_LIVE_TEST_H
#define ASHPRENGER_MAIL_SMTP_LIVE_TEST_H

#include <cstdint>
#include <string>

// Where and how the SMTP live test works
struct smtp_test_config {
    std::string host;           // the SMTP server
    // The certificate is not checked in this project (development); a program for the users keeps it true
    bool verify_certificate {false};
    std::string imap_host;      // the IMAP server of the same account: it is used to check that the messages have come
    std::string user;
    std::string password;
    std::string recipient;      // the messages go to this address only; it is the address of the test account
    uint16_t tls_port {0};      // 0 is the usual port (465)
    uint16_t starttls_port {0}; // 0 is the usual port (587)
    // A local test server (tests/tools/fake_smtp_server.py) is used: its rules (the wrong password, the refused
    // recipients, the limit of the size, OAuth) are tested as well, and there is no IMAP to check the delivery
    bool local {false};
};

// Runs the live test of the SMTP client against a real server: it logs in with TLS and with STARTTLS, sends a few messages
// to the account itself, checks by IMAP that they have come and removes them from INBOX. `filter` is a part of the
// name of the tests that must run (all of them by default). Returns 0 if no test has failed.
int run_smtp_live_test(const smtp_test_config& config, const std::string& filter = {});

#endif //ASHPRENGER_MAIL_SMTP_LIVE_TEST_H
