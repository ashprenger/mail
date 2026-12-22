// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "live_test.h"
#include "smtp_live_test.h"

// The account of the live tests. The IMAP test works with copies of one message in temporary folders and removes
// them, see tests/live_test.cpp. The SMTP test sends a few messages to the account itself, checks by IMAP that they
// have come and removes them from INBOX, see tests/smtp_live_test.cpp.
//
//   mail                 both tests
//   mail imap [filter]   the IMAP test only
//   mail smtp [filter]   the SMTP test only
//   mail imap-local      the IMAP test with the local server tests/tools/fake_imap_server.py (port 2993)
//   mail smtp-local      the SMTP test with the local server tests/tools/fake_smtp_server.py (ports 2465 and 2587)
//   mail filter          both tests, only the tests that have the filter in their names
namespace {
    std::string env_or(const char* name, const std::string& fallback) {
        if (const char* value = std::getenv(name); value && *value) return value;
        return fallback;
    }
}

int main(int argc, char** argv) {
    // The account of the live tests is taken from the environment, so no credentials are stored in the source:
    // MAIL_IMAP_HOST, MAIL_IMAP_USER, MAIL_IMAP_PASSWORD, MAIL_SMTP_HOST, MAIL_SMTP_USER, MAIL_SMTP_PASSWORD,
    // MAIL_SMTP_RECIPIENT.
    const std::string imap_host = env_or("MAIL_IMAP_HOST", "mail.cogniwoven.com");
    const std::string imap_user = env_or("MAIL_IMAP_USER", "test@cogniwoven.com");
    const std::string imap_password = env_or("MAIL_IMAP_PASSWORD", "");
    const std::string smtp_host = env_or("MAIL_SMTP_HOST", "mail.cogniwoven.com");
    const std::string smtp_user = env_or("MAIL_SMTP_USER", imap_user);
    const std::string smtp_password = env_or("MAIL_SMTP_PASSWORD", imap_password);
    const std::string smtp_recipient = env_or("MAIL_SMTP_RECIPIENT", smtp_user);

    const live_test_config imap_config {
        .host = imap_host,
        .user = imap_user,
        .password = imap_password
    };
    smtp_test_config smtp_config {
        .host = smtp_host,
        .imap_host = imap_host,
        .user = smtp_user,
        .password = smtp_password,
        .recipient = smtp_recipient
    };

    const std::string first = argc > 1 ? argv[1] : "";
    const bool only_imap = first == "imap";
    const bool local = first == "smtp-local";
    if (first == "imap-local") {
        // tests/tools/run_imap_local.sh starts the server tests/tools/fake_imap_server.py
        const live_test_config local_config {.host = "127.0.0.1", .port = 2993, .user = "user@example.com", .password = "secret", .local = true};
        return run_live_test(local_config, argc > 2 ? argv[2] : "");
    }
    const bool only_smtp = first == "smtp" || local;
    const std::string filter = (only_imap || only_smtp) ? (argc > 2 ? argv[2] : "") : first;

    if (local) {
        smtp_config = {.host = "127.0.0.1", .user = "user@example.com", .password = "secret", .recipient = "user@example.com",
            .tls_port = 2465, .starttls_port = 2587, .local = true};
    }

    int failed = 0;
    if (!only_smtp)
        failed += run_live_test(imap_config, filter);
    if (!only_imap) {
        if (!only_smtp) std::cout << "\n";
        failed += run_smtp_live_test(smtp_config, filter);
    }
    return failed ? 1 : 0;
}
