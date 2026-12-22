// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Synchronous IMAP Domain API: the same scenario as imap_async.cpp with blocking calls.
// Failures are reported as std::system_error.

#include <iostream>

#include <ashprenger/mail/imap.h>

using namespace ashprenger::mail;

int main() {
    try {
        imap::sync_domain::connection conn("imap.example.com", std::nullopt, {});
        conn.connect("user@example.com", "password");

        const auto root = conn.list_folders();
        std::cout << "Folders in the tree: " << root->size() << "\n";

        const auto inbox = conn.open_folder("INBOX");
        imap::domain::search_query query;   // default: all messages
        const auto result = conn.search(inbox, query);
        std::cout << "Messages in INBOX: " << result.uids.size() << "\n";

        if (!result.uids.empty()) {
            const auto ref = imap::domain::message_ref::uid(result.uids.front());
            const auto messages = conn.fetch_summary(inbox, ref);
            if (!messages.empty())
                std::cout << "Subject: " << messages.front().subject.value_or("(none)") << "\n";
        }
        conn.logout();
    } catch (const std::system_error& error) {
        std::cerr << "IMAP error: " << error.what() << "\n";
        return 1;
    }
    return 0;
}
