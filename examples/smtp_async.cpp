// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Asynchronous SMTP Domain API: connect, send a message and quit.

#include <iostream>
#include <boost/asio.hpp>

#include <ashprenger/mail/smtp.h>

using namespace ashprenger::mail;

int main() {
    boost::asio::io_context io;
    smtp::async_domain::connection_options options;
    options.protection = smtp::security::starttls;
    auto conn = smtp::async_domain::create_connection(io, "smtp.example.com", std::nullopt, options);

    smtp::async_domain::connect(conn, "user@example.com", "password",
        smtp::status_lambda_t([&](const smtp::error_code& ec, const std::string& message) {
            if (ec) {
                std::cerr << "SMTP connect failed: " << ec.message() << " (" << message << ")\n";
                return;
            }
            ::ashprenger::mail::message mail;
            mail.from("user@example.com", "User")
                .to("anna@example.com", "Anna")
                .subject("Hello from the async example")
                .text("This message was sent by the SMTP Domain API.");

            smtp::async_domain::send(conn, mail, smtp::object_lambda_t(
                [&](const smtp::error_code& send_ec, const std::string& send_message, const std::shared_ptr<smtp::object>& obj) {
                    if (send_ec) {
                        std::cerr << "Send failed: " << send_message << "\n";
                    } else if (const auto result = std::dynamic_pointer_cast<smtp::send_result>(obj)) {
                        std::cout << "Sent " << result->size() << " bytes\n";
                    }
                    smtp::async_domain::quit(conn);
                }));
        }));

    io.run();
    return 0;
}
