// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Synchronous SMTP Domain API: the same scenario as smtp_async.cpp with blocking calls.

#include <iostream>

#include <ashprenger/mail/smtp.h>

using namespace ashprenger::mail;

int main() {
    try {
        smtp::sync_domain::connection_options options;
        options.protection = smtp::security::starttls;
        smtp::sync_domain::connection conn("smtp.example.com", std::nullopt, options);
        conn.connect("user@example.com", "password");

        ::ashprenger::mail::message mail;
        mail.from("user@example.com", "User")
            .to("anna@example.com", "Anna")
            .subject("Hello from the sync example")
            .text("This message was sent by the SMTP Domain API.");

        const auto result = conn.send(mail);
        std::cout << "Sent " << result->size() << " bytes\n";
        conn.quit();
    } catch (const std::system_error& error) {
        std::cerr << "SMTP error: " << error.what() << "\n";
        return 1;
    }
    return 0;
}
