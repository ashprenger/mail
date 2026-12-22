// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// The checks of the SMTP client that need no server: the headers that only the library may make (message::header) and
// the refusal of a password over an unencrypted connection (command::authenticate). Returns 0 if everything has passed.

#include <iostream>
#include <memory>
#include <string>
#include <boost/asio.hpp>

#include <ashprenger/mail/smtp/command.h>
#include <ashprenger/mail/message/message.h>
#include "access.h"
#include "render.h"

namespace {
    namespace asio = boost::asio;
    using namespace ashprenger::mail;

    int failures = 0;
    int checks = 0;

    void check(const bool condition, const std::string& name, const std::string& detail = {}) {
        ++checks;
        if (condition) return;
        ++failures;
        std::cout << "FAIL  " << name << (detail.empty() ? "" : ": " + detail) << std::endl;
    }

    ::ashprenger::mail::message base() {
        ::ashprenger::mail::message m;
        m.from("sender@example.com", "Sender").to("anna@example.com", "Anna").subject("Hello").text("Hi!");
        return m;
    }

    // ---------------------------------------------------------------- the headers that the library makes itself
    void test_reserved_headers() {
        const auto refuses = [](const std::string& name) {
            ::ashprenger::mail::message m = base();
            m.header(name, "somebody@example.com");
            return !m.valid() && m.problem().find(name) != std::string::npos;
        };

        // A user header would duplicate them or contradict them; the names are case-insensitive as in RFC 5322
        for (const auto* name : {"Bcc", "bcc", "From", "Date", "To", "Cc", "Reply-To", "Subject", "Message-ID", "message-id",
                 "MIME-Version", "Content-Type", "Content-Transfer-Encoding", "Content-Disposition", "Content-ID",
                 "X-Priority", "Importance", "Disposition-Notification-To", "Return-Path", "Received", "DKIM-Signature"})
            check(refuses(name), std::string("the header \"") + name + "\" is refused");

        // Everything else belongs to the user
        for (const auto* name : {"List-Unsubscribe", "X-Mailer", "User-Agent", "Sender", "Resent-To", "X-Custom"}) {
            ::ashprenger::mail::message m = base();
            m.header(name, "a value");
            check(m.valid(), std::string("the header \"") + name + "\" is allowed", m.problem());
        }

        // The setters of the library still do their work
        ::ashprenger::mail::message m = base();
        m.bcc("boss@example.com").message_id("<fixed@example.com>").read_receipt();
        check(m.valid(), "the setters of the reserved headers still work", m.problem());
    }

    void test_bcc_is_not_written() {
        ::ashprenger::mail::message m = base();
        m.bcc("boss@example.com").header("Bcc", "boss@example.com").header("X-Custom", "kept");
        check(!m.valid(), "a message with a user \"Bcc\" is invalid");

        smtp::detail::render_options options;
        options.date = "Fri, 11 Dec 2026 12:00:00 +0000";
        options.fixed_boundaries = true;
        const auto rendered = smtp::detail::access::render(m, options);
        std::string problem;
        const auto text = smtp::detail::whole_text(rendered, problem);
        check(text.has_value(), "the message is rendered", problem);
        if (!text) return;
        check(text->find("\r\nBcc:") == std::string::npos, "the refused Bcc header is not in the text");
        check(text->find("boss@example.com") == std::string::npos, "the hidden recipient is not in the text");
        check(text->find("X-Custom: kept") != std::string::npos, "the header of the user is in the text");
    }

    // ---------------------------------------------------------------- a password over an unencrypted connection
    struct answer {
        bool called {false};
        smtp::error_code ec;
    };

    void ask(const std::shared_ptr<smtp::connection>& conn, answer& result) {
        smtp::command::authenticate(conn, smtp::auth_method::plain, "user", "secret",
            smtp::status_lambda_t([&result](const smtp::error_code& ec, const std::string&) {
                result.called = true;
                result.ec = ec;
            }));
    }

    void test_insecure_auth() {
        asio::io_context io;

        // security::none: the password does not go before the user has allowed it, and nothing is sent
        {
            const auto conn = smtp::connection::create(io, "127.0.0.1", 25, smtp::security::none);
            answer result;
            ask(conn, result);
            check(result.called, "AUTH is refused at once on an unencrypted connection");
            check(result.ec == smtp::errc::insecure_auth_refused, "the error is insecure_auth_refused", result.ec.message());

            // The flag turns the check off: the command goes on and fails on the state of the connection instead
            conn->allow_insecure_auth(true);
            result = {};
            ask(conn, result);
            check(!result.called, "the refusal comes before the queue of the connection");
            io.run();
            check(result.called && result.ec == smtp::errc::not_connected, "allow_insecure_auth lets AUTH reach the connection",
                result.ec.message());
            io.restart();
        }

        // security::starttls: start() has to be called first, the flag of an unencrypted connection does not help
        {
            const auto conn = smtp::connection::create(io, "127.0.0.1", 587, smtp::security::starttls);
            answer result;
            ask(conn, result);
            check(result.called && result.ec == smtp::errc::encryption_required, "security::starttls needs the encryption",
                result.ec.message());
            conn->allow_insecure_auth(true);
            result = {};
            ask(conn, result);
            check(result.called && result.ec == smtp::errc::encryption_required, "allow_insecure_auth does not unlock starttls",
                result.ec.message());
        }

        // security::tls is encrypted from the first byte: nothing is refused beforehand
        {
            const auto conn = smtp::connection::create(io, "127.0.0.1", 465, smtp::security::tls);
            answer result;
            ask(conn, result);
            check(!result.called, "AUTH with security::tls is not refused beforehand");
            io.run();
            check(result.called && result.ec == smtp::errc::not_connected, "AUTH with security::tls reaches the connection",
                result.ec.message());
        }
    }
}

int main() {
    test_reserved_headers();
    test_bcc_is_not_written();
    test_insecure_auth();

    if (failures) std::cout << failures << " of " << checks << " checks failed" << std::endl;
    else std::cout << "all right (" << checks << " checks)" << std::endl;
    return failures ? 1 : 0;
}
