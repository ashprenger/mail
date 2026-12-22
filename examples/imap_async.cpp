// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Asynchronous IMAP Domain API: connect, list the folder tree, search and read a message.

#include <iostream>
#include <boost/asio.hpp>

#include <ashprenger/mail/imap.h>

using namespace ashprenger::mail;

int main() {
    boost::asio::io_context io;
    auto conn = imap::async_domain::create_connection(io, "imap.example.com", std::nullopt, {});

    imap::async_domain::connect(conn, "user@example.com", "password",
        imap::status_lambda_t([&](const imap::error_code& ec, const std::string& message) {
            if (ec) {
                std::cerr << "IMAP connect failed: " << ec.message() << " (" << message << ")\n";
                return;
            }
            imap::async_domain::list_folders(conn, imap::object_lambda_t(
                [&](const imap::error_code& list_ec, const std::string& list_message, const std::shared_ptr<imap::object>& obj) {
                    if (list_ec) {
                        std::cerr << "LIST failed: " << list_message << "\n";
                        return;
                    }
                    const auto root = std::dynamic_pointer_cast<imap::folder_node>(obj);
                    if (!root) return;
                    std::cout << "Folders in the tree: " << root->size() << "\n";

                    imap::async_domain::open_folder(conn, "INBOX", false, imap::object_lambda_t(
                        [&](const imap::error_code& open_ec, const std::string& open_message, const std::shared_ptr<imap::object>& fobj) {
                            if (open_ec) {
                                std::cerr << "SELECT failed: " << open_message << "\n";
                                return;
                            }
                            const auto folder = std::dynamic_pointer_cast<imap::objects::folder>(fobj);
                            if (!folder) return;
                            imap::domain::search_query query;   // default: all messages
                            imap::async_domain::search(folder, query,
                                [&](const imap::error_code& search_ec, const std::string& search_message,
                                    const imap::domain::search_result& result) {
                                    if (search_ec) {
                                        std::cerr << "SEARCH failed: " << search_message << "\n";
                                        return;
                                    }
                                    std::cout << "Messages in INBOX: " << result.uids.size() << "\n";
                                    if (result.uids.empty()) return;
                                    const auto ref = imap::domain::message_ref::uid(result.uids.front());
                                    imap::async_domain::fetch_summary(folder, ref,
                                        [](const imap::error_code& fetch_ec, const std::string& fetch_message,
                                            const std::vector<imap::domain::message_info>& messages) {
                                            if (fetch_ec) {
                                                std::cerr << "FETCH failed: " << fetch_message << "\n";
                                                return;
                                            }
                                            if (!messages.empty())
                                                std::cout << "Subject: " << messages.front().subject.value_or("(none)") << "\n";
                                        });
                                });
                        }));
                }));
        }));

    io.run();
    return 0;
}
