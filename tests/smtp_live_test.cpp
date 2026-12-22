// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// A live test of the SMTP client, see smtp_live_test.h.
//
// Every message that is sent goes to the account of the test itself and has the tag "ashprenger-smtp-<time>" in
// its subject; at the end the messages are found by IMAP, checked and removed from INBOX.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <boost/asio.hpp>

#include "smtp_live_test.h"
#include "framework.h"
#include <ashprenger/mail/imap.h>
#include <ashprenger/mail/smtp.h>

using namespace ashprenger::mail;

namespace {
    using namespace live;

    std::string describe(const smtp::error_code& ec, const std::string& message) {
        return ec.message() + (message.empty() ? "" : " [" + message + "]");
    }

    using check_t = std::function<outcome(const std::shared_ptr<smtp::object>&)>;

    smtp::callback_t result_of(const done_t& done, check_t check = nullptr) {
        return smtp::object_lambda_t([done, check = std::move(check)](const smtp::error_code& ec, const std::string& message, const std::shared_ptr<smtp::object>& obj) {
            if (ec) return done(fail(describe(ec, message)));
            done(check ? check(obj) : pass());
        });
    }

    smtp::callback_t error_of(const done_t& done, const smtp::errc expected) {
        return smtp::status_lambda_t([done, expected](const smtp::error_code& ec, const std::string& message) {
            if (!ec) return done(fail("the command has not been refused"));
            if (ec != expected) return done(fail("another error: " + describe(ec, message)));
            done(pass(ec.message()));
        });
    }

    template <typename T>
    std::shared_ptr<T> as(const std::shared_ptr<smtp::object>& obj) { return std::dynamic_pointer_cast<T>(obj); }

    struct state {
        smtp_test_config config;
        std::string tag;
        asio::io_context* io {nullptr};
        std::shared_ptr<smtp::connection> conn;         // the one that is tested now
        std::shared_ptr<smtp::connection> conn2;        // one more
        std::shared_ptr<smtp::outbox> outbox;
        int sent {0};                                   // how many messages the server has accepted
        std::shared_ptr<imap::connection> imap_conn;
        std::shared_ptr<imap::objects::folder> inbox;
        std::vector<uint64_t> uids;                     // the sent messages as they lie in INBOX
        std::string file_path;                          // a file that is attached to a message
    };

    ::ashprenger::mail::message base_message(const state& st, const std::string& subject) {
        ::ashprenger::mail::message m;
        m.from(st.config.user, "Live Test").to(st.config.recipient, "Live Test").subject(st.tag + " " + subject);
        return m;
    }

    // A message goes by the connection; the check tells whether the answer is right
    void send_and_check(state& st, const smtp::message& m, const done_t& done, const size_t accepted = 1) {
        smtp::command::send(st.conn, m, result_of(done, [&st, accepted](const auto& obj) {
            const auto result = as<smtp::send_result>(obj);
            if (!result) return fail("no send_result object");
            if (result->accepted().size() != accepted || !result->all_accepted()) return fail("the recipients are not what was expected");
            if (result->message_id().empty() || result->size() == 0) return fail("no identifier or size");
            ++st.sent;
            return pass(std::to_string(result->size()) + " bytes, " + result->server_text());
        }));
    }

    void connect_test(suite& s, state& st, const std::string& prefix, const smtp::security security) {
        s.add(prefix + ": connect", [&st, security](const done_t& done) {
            const auto port = security == smtp::security::tls ? st.config.tls_port : st.config.starttls_port;
            st.conn = smtp::connection::create(*st.io, st.config.host, port ? std::optional<uint16_t>(port) : std::nullopt, security,
                st.config.verify_certificate);
            st.conn->async_connect([&st, security, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                if (st.conn->tls_active() != (security == smtp::security::tls)) return done(fail("the state of the encryption is wrong"));
                done(pass(message));
            });
        });
    }

    void add_tests(suite& s, state& st) {
        // ------------------------------------------------------------ the connection with TLS from the first byte
        connect_test(s, st, "tls", smtp::security::tls);

        s.add("tls: send before EHLO is refused", [&](const done_t& done) {
            smtp::command::send(st.conn, base_message(st, "must not go").text("x"), error_of(done, smtp::errc::not_greeted));
        });
        s.add("tls: authenticate before EHLO is refused", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, st.config.password, error_of(done, smtp::errc::not_greeted));
        });
        s.add("tls: ehlo", [&](const done_t& done) {
            smtp::command::ehlo(st.conn, "", result_of(done, [](const auto& obj) {
                const auto info = as<smtp::server_info>(obj);
                if (!info) return fail("no server_info object");
                if (info->domain().empty()) return fail("no name of the server");
                if (!info->supports(smtp::auth_method::plain)) return fail("PLAIN is not offered");
                if (info->starttls()) return fail("STARTTLS is offered on an encrypted connection");
                return pass(info->domain() + ", " + std::to_string(info->size()) + " extensions, size limit " + std::to_string(info->size_limit().value_or(0)));
            }));
        });
        s.add("tls: ehlo again (json callback)", [&](const done_t& done) {
            smtp::command::ehlo(st.conn, "client.example", smtp::json_lambda_t([done](const smtp::error_code& ec, const std::string& message, ashprenger::json::object json) {
                if (ec) return done(fail(describe(ec, message)));
                done(json.contains("SERVER_INFO") ? pass() : fail("no SERVER_INFO in the json"));
            }));
        });
        s.add("tls: ehlo with a bad name is refused", [&](const done_t& done) {
            smtp::command::ehlo(st.conn, "bad name\r\nRSET", error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: starttls on an encrypted connection is refused", [&](const done_t& done) {
            smtp::command::starttls(st.conn, error_of(done, smtp::errc::tls_already_active));
        });
        s.add("tls: authenticate with an empty password is refused", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, "", error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: a wrong password is refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server: a real account must not get a wrong password")) return;
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, "wrong", error_of(done, smtp::errc::authentication_failed));
        });
        s.add("tls: authenticate (plain)", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, st.config.password, result_of(done, [&](const auto&) {
                return st.conn->authenticated() ? pass() : fail("the connection does not know that it is authenticated");
            }));
        });
        s.add("tls: authenticate again is refused", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, st.config.password, error_of(done, smtp::errc::already_authenticated));
        });
        s.add("tls: noop", [&](const done_t& done) { smtp::command::noop(st.conn, result_of(done)); });
        s.add("tls: reset", [&](const done_t& done) { smtp::command::reset(st.conn, result_of(done)); });
        s.add("tls: commands run in the order they were given", [&](const done_t& done) {
            const auto order = std::make_shared<std::vector<int>>();
            for (int i = 1; i <= 3; ++i)
                smtp::command::noop(st.conn, smtp::status_lambda_t([order, i, done](const smtp::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    order->push_back(i);
                    if (i == 3) done(*order == std::vector<int>({1, 2, 3}) ? pass() : fail("the order is wrong"));
                }));
        });

        // wrong messages are refused before anything is sent
        s.add("tls: a message without a sender is refused", [&](const done_t& done) {
            smtp::message m;
            m.to(st.config.recipient).subject("x").text("x");
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: a message without a recipient is refused", [&](const done_t& done) {
            smtp::message m;
            m.from(st.config.user).subject("x").text("x");
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: a wrong address is refused", [&](const done_t& done) {
            smtp::command::send(st.conn, base_message(st, "x").to("not an address"), error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: a header injection is refused", [&](const done_t& done) {
            smtp::message m = base_message(st, "x");
            m.subject("hello\r\nBcc: someone@example.com");
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::invalid_argument));
        });
        s.add("tls: a missing file is refused", [&](const done_t& done) {
            smtp::message m = base_message(st, "x");
            m.attach_file("/nonexistent/file.txt");
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::invalid_argument));
        });

        // the messages that really go
        s.add("tls: send a text", [&](const done_t& done) {
            send_and_check(st, base_message(st, "text").text("Hello!\nThis is a test of the SMTP client."), done);
        });
        s.add("tls: send national characters, html and attachments", [&](const done_t& done) {
            st.file_path = (std::filesystem::temp_directory_path() / "ashprenger-smtp-test.csv").string();
            std::ofstream(st.file_path) << "a;b\n1;2\n";

            smtp::message m;
            m.from(st.config.user, "Тестировщик").to(st.config.recipient, "Получатель \"тест\"").subject(st.tag + " Тест русского текста ✓");
            m.text("Привет, мир!\nВторая строка.").html("<p>Привет, <b>мир</b>!</p>");
            m.attach("отчёт.txt", "text/plain", "данные отчёта\n");
            std::string binary;
            for (int i = 0; i < 2048; ++i) binary.push_back(static_cast<char>(i % 256));
            m.attach("data.bin", "application/octet-stream", binary);
            m.attach_file(st.file_path);
            m.priority(smtp::priority::high).header("X-Live-Test", "yes");
            send_and_check(st, m, done);
        });
        s.add("tls: send lines with points, a long line and the same address twice", [&](const done_t& done) {
            smtp::message m = base_message(st, "points");
            m.cc(st.config.recipient);                  // the same address: the server must get it once
            m.text(".\n.hidden\n..two\n" + std::string(1500, 'x') + "\nthe last line has no end");
            send_and_check(st, m, done);
        });
        s.add("tls: a refused recipient is reported", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m = base_message(st, "one recipient is refused");
            m.cc("reject@example.com").text("x");
            smtp::command::send(st.conn, m, result_of(done, [&st](const auto& obj) {
                const auto result = as<smtp::send_result>(obj);
                if (!result || result->accepted().size() != 1 || result->rejected().size() != 1) return fail("the lists are wrong");
                if (result->rejected().front().code != 550 || result->rejected().front().email != "reject@example.com") return fail("the refused recipient is wrong");
                ++st.sent;
                return pass(result->rejected().front().reason);
            }));
        });
        s.add("tls: all the recipients refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m;
            m.from(st.config.user).to("reject@example.com").subject("x").text("x");
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::no_recipient_accepted));
        });
        s.add("tls: the session works after a refused message", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            send_and_check(st, base_message(st, "after a refused message").text("The session is in order."), done);
        });
        s.add("tls: a too big message is refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server (it has a small limit)")) return;
            smtp::message m = base_message(st, "too big");
            m.attach("big.bin", "application/octet-stream", std::string(1'200'000, 'z'));
            smtp::command::send(st.conn, m, error_of(done, smtp::errc::message_too_big));
        });
        // the extensions of the local server: SMTPUTF8, IDN, DSN, inline parts, a big file by BDAT, the transformation
        s.add("tls: an address with national characters (SMTPUTF8)", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m;
            m.from(st.config.user).to("испытание@пример.рф", "Испытание").subject(st.tag + " utf8 address").text("x");
            send_and_check(st, m, done);
        });
        s.add("tls: a domain with national characters (IDN)", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m;
            m.from(st.config.user).to("idn@пример.рф").subject(st.tag + " idn domain").text("x");
            send_and_check(st, m, done);
        });
        s.add("tls: DSN, the envelope sender and the read receipt", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m = base_message(st, "dsn");
            m.text("x").envelope_from("bounces@example.com").read_receipt()
                .delivery_status({smtp::dsn::success | smtp::dsn::failure, true, "ENV-1"});
            send_and_check(st, m, done);
        });
        s.add("tls: an inline picture", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            std::string png;
            for (int i = 0; i < 256; ++i) png.push_back(static_cast<char>(i));
            smtp::message m = base_message(st, "inline picture");
            m.text("A picture.").html("<p>A picture: <img src=\"cid:logo\"></p>").attach_inline("logo", "logo.png", "image/png", png);
            send_and_check(st, m, done);
        });
        s.add("tls: a big file goes in blocks (BDAT)", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            const auto path = (std::filesystem::temp_directory_path() / "ashprenger-big.bin").string();
            {
                std::ofstream file(path, std::ios::binary);
                for (int i = 0; i < 600000; ++i) file.put(static_cast<char>(i * 7 % 256));
            }
            smtp::message m = base_message(st, "big file");
            m.text("A big file.").attach_file(path);
            send_and_check(st, m, done);
        });
        s.add("tls: the text is transformed before sending", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m = base_message(st, "transform");
            m.text("x").transform([](std::string text) { return "X-Signed: yes\r\n" + text; });
            send_and_check(st, m, done);
        });
        s.add("tls: a temporary refusal has its enhanced code", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::message m = base_message(st, "temporary refusal");
            m.cc("busy1@example.com").text("x");
            smtp::command::send(st.conn, m, result_of(done, [&st](const auto& obj) {
                const auto result = as<smtp::send_result>(obj);
                if (!result || result->rejected().size() != 1) return fail("the lists are wrong");
                const auto& refused = result->rejected().front();
                if (refused.code != 451 || refused.status != "4.2.1" || !refused.temporary()) return fail("code " + std::to_string(refused.code) + ", status " + refused.status);
                ++st.sent;
                return pass(refused.reason);
            }));
        });
        s.add("tls: an address with national characters is refused without SMTPUTF8", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, st.config.starttls_port, smtp::security::starttls, false);
            st.conn2->async_connect([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::start(st.conn2, "client.example");
                smtp::command::authenticate(st.conn2, smtp::auth_method::plain, st.config.user, st.config.password);
                smtp::message m;
                m.from(st.config.user).to("испытание@пример.рф").subject("x").text("x");
                smtp::command::send(st.conn2, m, error_of(done, smtp::errc::smtputf8_unsupported));
            });
        });
        s.add("tls: send before start is refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, st.config.starttls_port, smtp::security::starttls, false);
            st.conn2->async_connect([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::send(st.conn2, base_message(st, "must not go").text("x"), error_of(done, smtp::errc::encryption_required));
            });
        });
        s.add("tls: 8bit text by DATA (no CHUNKING)", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            if (!need(done, st.conn2 && st.conn2->connected(), "the connection of the previous test is not open")) return;
            // The connection of the STARTTLS server has no CHUNKING: it has to be started and logged in first
            smtp::command::start(st.conn2, "client.example", smtp::status_lambda_t([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::authenticate(st.conn2, smtp::auth_method::plain, st.config.user, st.config.password,
                    smtp::status_lambda_t([&st, done](const smtp::error_code& ec2, const std::string& message2) {
                        if (ec2) return done(fail(describe(ec2, message2)));
                        smtp::message m = base_message(st, "eightbit by data");
                        m.text("Привет по DATA");
                        smtp::command::send(st.conn2, m, result_of(done, [&st](const auto& obj) {
                            const auto result = as<smtp::send_result>(obj);
                            if (!result || !result->all_accepted()) return fail("not accepted");
                            ++st.sent;
                            smtp::command::quit(st.conn2);
                            return pass();
                        }));
                    }));
            }));
        });
        s.add("tls: quit", [&](const done_t& done) {
            smtp::command::quit(st.conn, result_of(done, [&](const auto&) { return st.conn->connected() ? fail("still connected") : pass(); }));
        });
        s.add("tls: a command after quit is refused", [&](const done_t& done) {
            smtp::command::noop(st.conn, smtp::status_lambda_t([done](const smtp::error_code& ec, const std::string&) {
                done(ec == boost::asio::error::not_connected ? pass() : fail(ec ? ec.message() : "no error"));
            }));
        });

        // ------------------------------------------------------------ the connection with STARTTLS
        connect_test(s, st, "starttls", smtp::security::starttls);
        s.add("starttls: authenticate before start is refused", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::plain, st.config.user, st.config.password, error_of(done, smtp::errc::encryption_required));
        });
        s.add("starttls: send before start is refused", [&](const done_t& done) {
            smtp::command::send(st.conn, base_message(st, "must not go").text("x"), error_of(done, smtp::errc::encryption_required));
        });
        s.add("starttls: start (EHLO, STARTTLS, EHLO)", [&](const done_t& done) {
            smtp::command::start(st.conn, "client.example", result_of(done, [&](const auto& obj) {
                const auto info = as<smtp::server_info>(obj);
                if (!info) return fail("no server_info object");
                if (!st.conn->tls_active()) return fail("the connection is not encrypted");
                return info->supports(smtp::auth_method::login) ? pass() : fail("LOGIN is not offered after STARTTLS");
            }));
        });
        s.add("starttls: send before the login is refused", [&](const done_t& done) {
            smtp::command::send(st.conn, base_message(st, "must not go").text("x"), smtp::status_lambda_t(
                [done](const smtp::error_code& ec, const std::string& message) {
                    if (!ec) return done(fail("the command has not been refused"));
                    // 530 at MAIL gives authentication_required; a server may reject the client at RCPT (554) instead
                    if (ec != smtp::errc::authentication_required && ec != smtp::errc::no_recipient_accepted)
                        return done(fail("another error: " + describe(ec, message)));
                    done(pass(ec.message()));
                }));
        });
        s.add("starttls: authenticate (login)", [&](const done_t& done) {
            smtp::command::authenticate(st.conn, smtp::auth_method::login, st.config.user, st.config.password, result_of(done));
        });
        s.add("starttls: send a text", [&](const done_t& done) {
            send_and_check(st, base_message(st, "text by STARTTLS").text("This message went through STARTTLS."), done);
        });
        s.add("starttls: quit", [&](const done_t& done) { smtp::command::quit(st.conn, result_of(done)); });

        // ------------------------------------------------------------ OAuth and a server that does not answer (the local server only)
        connect_test(s, st, "oauth", smtp::security::tls);
        s.add("oauth: start", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::command::start(st.conn, "client.example", result_of(done, [](const auto& obj) {
                const auto info = as<smtp::server_info>(obj);
                return info && info->supports(smtp::auth_method::oauth) ? pass() : fail("XOAUTH2 is not offered");
            }));
        });
        s.add("oauth: a wrong token is refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::command::authenticate(st.conn, smtp::auth_method::oauth, st.config.user, "badtoken", error_of(done, smtp::errc::authentication_failed));
        });
        s.add("oauth: authenticate with the token", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::command::authenticate(st.conn, smtp::auth_method::oauth, st.config.user, "goodtoken", result_of(done));
        });
        s.add("oauth: a server that does not answer gives a time-out", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn->reply_timeout(std::chrono::seconds(2));
            smtp::message m = base_message(st, "nobody answers");
            m.to("hang@example.com").text("x");
            smtp::command::send(st.conn, m, smtp::status_lambda_t([&st, done](const smtp::error_code& ec, const std::string&) {
                if (ec != boost::asio::error::timed_out) return done(fail(ec ? ec.message() : "no error"));
                done(st.conn->connected() ? fail("the connection is still open") : pass());
            }));
        });

        // ------------------------------------------------------------ the ways of authentication (the local server only)
        const auto login_test = [&](const std::string& name, const smtp::auth_method method, const std::string& secret, const std::optional<smtp::errc> expected) {
            s.add("sasl: " + name, [&st, method, secret, expected](const done_t& done) {
                if (!need(done, st.config.local, "only with the local server")) return;
                st.conn2 = smtp::connection::create(*st.io, st.config.host, st.config.tls_port, smtp::security::tls, false);
                st.conn2->async_connect([&st, method, secret, expected, done](const smtp::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    smtp::command::start(st.conn2, "client.example");
                    smtp::command::authenticate(st.conn2, method, st.config.user, secret, expected ? error_of(done, *expected) : result_of(done));
                    smtp::command::quit(st.conn2);
                });
            });
        };
        login_test("scram-sha-256", smtp::auth_method::scram_sha256, "secret", std::nullopt);
        login_test("scram-sha-256 with a wrong password", smtp::auth_method::scram_sha256, "wrong", smtp::errc::authentication_failed);
        login_test("cram-md5", smtp::auth_method::cram_md5, "secret", std::nullopt);
        login_test("cram-md5 with a wrong password", smtp::auth_method::cram_md5, "wrong", smtp::errc::authentication_failed);
        login_test("oauthbearer", smtp::auth_method::oauthbearer, "goodtoken", std::nullopt);
        login_test("oauthbearer with a wrong token", smtp::auth_method::oauthbearer, "badtoken", smtp::errc::authentication_failed);

        // ------------------------------------------------------------ strange servers (the local server only)
        const auto ehlo_test = [&](const std::string& name, const std::string& client, const std::function<outcome(const smtp::error_code&, const std::shared_ptr<smtp::object>&)>& check) {
            s.add("server: " + name, [&st, client, check](const done_t& done) {
                if (!need(done, st.config.local, "only with the local server")) return;
                st.conn2 = smtp::connection::create(*st.io, st.config.host, st.config.tls_port, smtp::security::tls, false);
                st.conn2->async_connect([&st, client, check, done](const smtp::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    smtp::command::start(st.conn2, client, smtp::object_lambda_t([check, done](const smtp::error_code& ec2, const std::string&, const std::shared_ptr<smtp::object>& obj) {
                        done(check(ec2, obj));
                    }));
                });
            });
        };
        ehlo_test("an old server gets HELO", "helo-only", [&st](const smtp::error_code& ec, const std::shared_ptr<smtp::object>& obj) {
            const auto info = as<smtp::server_info>(obj);
            if (ec || !info) return fail(ec ? ec.message() : "no server_info");
            smtp::command::quit(st.conn2);
            return info->empty() ? pass(info->domain()) : fail("an old server has extensions");
        });
        ehlo_test("a reply with two codes is a protocol error", "mixed", [&st](const smtp::error_code& ec, const auto&) {
            return ec == smtp::errc::protocol_error && !st.conn2->connected() ? pass(ec.message()) : fail(ec ? ec.message() : "no error");
        });
        ehlo_test("a too long line of a reply ends the connection", "long", [&st](const smtp::error_code& ec, const auto&) {
            return ec && !st.conn2->connected() ? pass(ec.message()) : fail(ec ? "still connected" : "no error");
        });
        ehlo_test("a reply of too many lines ends the connection", "many", [&st](const smtp::error_code& ec, const auto&) {
            return ec == smtp::errc::protocol_error && !st.conn2->connected() ? pass(ec.message()) : fail(ec ? ec.message() : "no error");
        });
        s.add("server: 421 in the greeting", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, 2521, smtp::security::none);
            st.conn2->async_connect(std::get<smtp::status_lambda_t>(error_of(done, smtp::errc::service_unavailable)));
        });
        s.add("server: without STARTTLS the client does not go on", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, 2522, smtp::security::starttls);
            st.conn2->async_connect([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::start(st.conn2, "client.example", error_of(done, smtp::errc::starttls_unsupported));
            });
        });
        s.add("server: a password in the open needs allow_insecure_auth", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, 2522, smtp::security::none);
            st.conn2->async_connect([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::start(st.conn2, "client.example", smtp::status_lambda_t([&st, done](const smtp::error_code& ec2, const std::string& message2) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    smtp::command::authenticate(st.conn2, smtp::auth_method::plain, st.config.user, st.config.password,
                        error_of(done, smtp::errc::insecure_auth_refused));
                }));
            });
        });
        s.add("server: allow_insecure_auth lets AUTH go to a plain server", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, 2522, smtp::security::none);
            st.conn2->allow_insecure_auth(true);
            st.conn2->async_connect([&st, done](const smtp::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                smtp::command::start(st.conn2, "client.example", smtp::status_lambda_t([&st, done](const smtp::error_code& ec2, const std::string& message2) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    // The flag has opened the way: the refusal is now the one of the server, which offers no AUTH in the open
                    smtp::command::authenticate(st.conn2, smtp::auth_method::plain, st.config.user, st.config.password,
                        error_of(done, smtp::errc::auth_method_unsupported));
                }));
            });
        });
        s.add("server: a certificate that cannot be checked is refused", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            st.conn2 = smtp::connection::create(*st.io, st.config.host, st.config.tls_port, smtp::security::tls, true);
            st.conn2->async_connect([done](const smtp::error_code& ec, const std::string&) {
                done(ec ? pass(ec.message()) : fail("a self-signed certificate is accepted"));
            });
        });

        s.add("domain: connect and send", [&](const done_t& done) {
            smtp::domain::connection_options opts;
            opts.protection = smtp::security::starttls;
            opts.verify_certificate = st.config.verify_certificate;
            const std::optional<uint16_t> port = st.config.starttls_port ? std::optional<uint16_t>(st.config.starttls_port) : std::nullopt;
            const auto conn = smtp::domain::create_connection(*st.io, st.config.host, port, opts);
            smtp::domain::connect(conn, st.config.user, st.config.password, smtp::status_lambda_t(
                [&, done, conn](const smtp::error_code& ec, const std::string& message) {
                    if (ec) return done(fail(describe(ec, message)));
                    if (!conn->authenticated()) return done(fail("domain connect did not authenticate"));
                    smtp::domain::send(conn, base_message(st, "domain send").text("domain text"), smtp::object_lambda_t(
                        [&, done, conn](const smtp::error_code& ec2, const std::string& message2, const std::shared_ptr<smtp::object>& obj) {
                            if (ec2) return done(fail(describe(ec2, message2)));
                            const auto result = as<smtp::send_result>(obj);
                            if (!result || !result->all_accepted()) return done(fail("domain send has no accepted recipient"));
                            ++st.sent;
                            smtp::domain::quit(conn, smtp::status_lambda_t(
                                [done, result](const smtp::error_code& ec3, const std::string& message3) {
                                    done(ec3 ? fail(describe(ec3, message3)) : pass("domain send, " + std::to_string(result->size()) + " bytes"));
                                }));
                        }));
                }));
        });

        s.add("sync_domain: connect, send and quit", [&](const done_t& done) {
            try {
                smtp::sync_domain::connection_options opts;
                opts.protection = smtp::security::starttls;
                opts.verify_certificate = st.config.verify_certificate;
                const std::optional<uint16_t> port = st.config.starttls_port ? std::optional<uint16_t>(st.config.starttls_port) : std::nullopt;
                smtp::sync_domain::connection conn(st.config.host, port, opts);
                conn.connect(st.config.user, st.config.password);
                const auto result = conn.send(base_message(st, "sync domain send").text("sync text"));
                if (!result || !result->all_accepted()) return done(fail("no accepted recipient in sync send"));
                ++st.sent;
                conn.quit();
                done(pass("sync send, " + std::to_string(result->size()) + " bytes"));
            } catch (const std::exception& e) {
                done(fail(std::string("sync domain threw: ") + e.what()));
            }
        });
        s.add("sync_domain: wrong password throws", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            try {
                smtp::sync_domain::connection_options opts;
                opts.protection = smtp::security::tls;
                opts.verify_certificate = false;
                smtp::sync_domain::connection conn(st.config.host, st.config.tls_port, opts);
                bool thrown = false;
                try {
                    conn.connect(st.config.user, "definitely-wrong");
                } catch (const std::system_error& e) {
                    thrown = true;
                    if (e.code() != make_error_code(smtp::errc::authentication_failed))
                        return done(fail("wrong error: " + std::string(e.what())));
                }
                if (!thrown) return done(fail("wrong password did not throw"));
                done(pass());
            } catch (const std::exception& e) {
                done(fail(std::string("unexpected exception: ") + e.what()));
            }
        });
        s.add("sync_domain: outbox send", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            try {
                smtp::sync_domain::account where;
                where.host = st.config.host;
                where.port = st.config.tls_port;
                where.protection = smtp::security::tls;
                where.verify_certificate = false;
                where.client_name = "client.example";
                where.user = st.config.user;
                where.secret = st.config.password;
                smtp::sync_domain::outbox out(where, 1, {.attempts = 2, .first_delay = std::chrono::milliseconds(200),
                    .factor = 2.0, .max_delay = std::chrono::seconds(1)});
                const auto result = out.send(base_message(st, "sync outbox send").text("sync outbox text"));
                if (!result || !result->all_accepted()) return done(fail("no accepted recipient in sync outbox"));
                ++st.sent;
                out.close();
                done(pass(result->server_text()));
            } catch (const std::exception& e) {
                done(fail(std::string("sync outbox threw: ") + e.what()));
            }
        });

        // ------------------------------------------------------------ the outbox: repetitions, reconnection, a pool (the local server only)
        s.add("outbox: create", [&](const done_t& done) {
            if (!need(done, st.config.local, "only with the local server")) return;
            smtp::account where {.host = st.config.host, .port = st.config.tls_port, .security = smtp::security::tls, .verify_certificate = false,
                .client_name = "client.example", .method = smtp::auth_method::plain, .user = st.config.user, .secret = st.config.password};
            st.outbox = smtp::outbox::create(*st.io, where, 3, {.attempts = 3, .first_delay = std::chrono::milliseconds(300),
                .factor = 2.0, .max_delay = std::chrono::seconds(2)});
            st.outbox->idle_timeout(std::chrono::seconds(2));
            done(pass());
        });
        const auto outbox_test = [&](const std::string& name, const std::string& subject, const std::string& cc, const size_t accepted) {
            s.add("outbox: " + name, [&st, subject, cc, accepted](const done_t& done) {
                if (!need(done, st.outbox != nullptr, "no outbox")) return;
                smtp::message m = base_message(st, subject);
                if (!cc.empty()) m.cc(cc);
                m.text("x");
                st.outbox->send(m, result_of(done, [&st, accepted](const auto& obj) {
                    const auto result = as<smtp::send_result>(obj);
                    if (!result || result->accepted().size() != accepted || !result->all_accepted()) return fail("the recipients are not what was expected");
                    ++st.sent;
                    return pass(result->server_text());
                }));
            });
        };
        outbox_test("a recipient refused for a while gets the message later", "outbox busy recipient", "busy2@example.com", 2);
        outbox_test("451 after the data: the message is sent again", "outbox busy data", "databusy@example.com", 2);
        outbox_test("a connection lost in the data is opened again", "outbox dropped data", "datadrop@example.com", 2);
        s.add("outbox: a permanent refusal is not repeated", [&](const done_t& done) {
            if (!need(done, st.outbox != nullptr, "no outbox")) return;
            smtp::message m;
            m.from(st.config.user).to("reject@example.com").subject("x").text("x");
            st.outbox->send(m, smtp::object_lambda_t([done](const smtp::error_code& ec, const std::string&, const std::shared_ptr<smtp::object>& obj) {
                const auto result = as<smtp::send_result>(obj);
                if (ec != smtp::errc::no_recipient_accepted) return done(fail(ec ? ec.message() : "no error"));
                done(result && result->rejected().size() == 1 && result->rejected().front().code == 550 ? pass(ec.message()) : fail("the refused recipient is not reported"));
            }));
        });
        s.add("outbox: three connections send six messages", [&](const done_t& done) {
            if (!need(done, st.outbox != nullptr, "no outbox")) return;
            const auto left = std::make_shared<int>(6);
            const auto failed = std::make_shared<std::string>();
            for (int i = 1; i <= 6; ++i) {
                st.outbox->send(base_message(st, "outbox pool " + std::to_string(i)).text("x"),
                    smtp::status_lambda_t([&st, left, failed, done](const smtp::error_code& ec, const std::string& message) {
                        if (ec) *failed = describe(ec, message);
                        else ++st.sent;
                        if (--*left == 0) done(failed->empty() ? pass() : fail(*failed));
                    }));
            }
        });
        s.add("outbox: close", [&](const done_t& done) {
            if (!need(done, st.outbox != nullptr, "no outbox")) return;
            if (st.outbox->pending() != 0) return done(fail("the queue is not empty"));
            st.outbox->close();
            st.outbox->send(base_message(st, "must not go").text("x"), error_of(done, smtp::errc::not_connected));
        });

        s.add("an unreachable server gives an error", [&](const done_t& done) {
            const auto closed = smtp::connection::create(*st.io, "127.0.0.1", 1, smtp::security::none);
            closed->async_connect([done](const smtp::error_code& ec, const std::string&) {
                done(ec ? pass(ec.message()) : fail("connected to a closed port"));
            });
        });

        // ------------------------------------------------------------ the messages must be in INBOX
        s.add("delivery: imap login", [&](const done_t& done) {
            if (!need(done, st.sent > 0 && !st.config.imap_host.empty(), "nothing was sent or there is no IMAP server")) return;
            st.imap_conn = imap::connection::create(*st.io, st.config.imap_host, std::nullopt, true, st.config.verify_certificate);
            st.imap_conn->async_connect(imap::status_lambda_t([&st, done](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                imap::command::login(st.imap_conn, st.config.user, st.config.password, imap::status_lambda_t([done](const imap::error_code& ec2, const std::string& message2) {
                    done(ec2 ? fail(describe(ec2, message2)) : pass());
                }));
            }));
        });
        s.add("delivery: the messages arrive", [&](const done_t& done) {
            if (!need(done, st.imap_conn != nullptr && st.imap_conn->authenticated(), "no imap session")) return;
            imap::command::select(st.imap_conn, "INBOX", imap::object_lambda_t([&st, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
                st.inbox = std::dynamic_pointer_cast<imap::objects::folder>(obj);
                if (ec || !st.inbox) return done(fail(describe(ec, message)));

                // the server may need a few seconds; the loop refers to itself and lets go at the end
                const auto attempt = std::make_shared<std::function<void(int)>>();
                const auto stop = [attempt, &st](const outcome& result, const done_t& d) {
                    boost::asio::post(*st.io, [attempt] { *attempt = nullptr; });
                    d(result);
                };
                *attempt = [&st, done, attempt, stop](const int n) {
                    imap::command::noop(st.imap_conn, imap::status_lambda_t(nullptr));
                    imap::command::search(st.inbox, imap::search_criteria::subject(st.tag), imap::object_lambda_t(
                        [&st, done, attempt, stop, n](const imap::error_code& ec2, const std::string& message2, const std::shared_ptr<imap::object>& found_obj) {
                            if (ec2) return stop(fail(describe(ec2, message2)), done);
                            st.uids.clear();
                            if (const auto found = std::dynamic_pointer_cast<imap::found>(found_obj))
                                for (const auto uid : *found) st.uids.push_back(uid);
                            if (static_cast<int>(st.uids.size()) >= st.sent) return stop(pass(std::to_string(st.uids.size()) + " messages after " + std::to_string(n * 3) + " s"), done);
                            if (n >= 25) return stop(fail("only " + std::to_string(st.uids.size()) + " of " + std::to_string(st.sent) + " messages have come"), done);

                            const auto timer = std::make_shared<boost::asio::steady_timer>(*st.io);
                            timer->expires_after(std::chrono::seconds(3));
                            timer->async_wait([attempt, n, timer](const boost::system::error_code&) { if (*attempt) (*attempt)(n + 1); });
                        }));
                };
                (*attempt)(0);
            }));
        }, 100);
        s.add("delivery: the messages are what was sent", [&](const done_t& done) {
            if (!need(done, !st.uids.empty(), "no messages")) return;
            imap::command::fetch(st.inbox, imap::message_set::uids(st.uids), {}, imap::object_lambda_t([&st, done](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
                const auto list = std::dynamic_pointer_cast<imap::messages>(obj);
                if (ec || !list) return done(fail(describe(ec, message)));

                int with_attachments = 0, national_subjects = 0;
                for (const auto& item : *list) {
                    if (item->from().empty() || item->from().front().email != st.config.user) return done(fail("the sender is wrong"));
                    if (item->to().empty() || item->to().front().email != st.config.recipient) return done(fail("the recipient is wrong"));
                    // The encoded words of the header come decoded: the subject and the name in UTF-8
                    if (item->subject() && item->subject()->ends_with("Тест русского текста ✓")
                        && item->from().front().name == "Тестировщик") ++national_subjects;
                    if (item->attachments().size() == 3) ++with_attachments;
                }
                if (national_subjects != 1) return done(fail("the subject with national characters is not decoded: " + std::to_string(national_subjects)));
                if (with_attachments != 1) return done(fail("no message has the three attachments"));
                done(pass(std::to_string(list->size()) + " messages checked"));
            }));
        });
        s.add("delivery: remove the messages from INBOX", [&](const done_t& done) {
            if (!need(done, !st.uids.empty() && st.inbox != nullptr, "no messages")) return;
            const auto set = imap::message_set::uids(st.uids);
            imap::command::store(st.inbox, set, imap::store_mode::add, {imap::flag::deleted}, {}, imap::status_lambda_t([&st, done, set](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                const auto caps = st.imap_conn ? st.imap_conn->capability() : nullptr;
                if (caps && caps->has("UIDPLUS"))
                    imap::command::expunge(st.inbox, set, imap::status_lambda_t([done](const imap::error_code& ec2, const std::string& message2) {
                        done(ec2 ? fail(describe(ec2, message2)) : pass());
                    }));
                else
                    imap::command::expunge(st.inbox, imap::status_lambda_t([done](const imap::error_code& ec2, const std::string& message2) {
                        done(ec2 ? fail(describe(ec2, message2)) : pass());
                    }));
            }));
        });
        s.add("delivery: imap logout", [&](const done_t& done) {
            if (!need(done, st.imap_conn != nullptr && st.imap_conn->authenticated(), "no imap session")) return;
            imap::command::logout(st.imap_conn, imap::status_lambda_t([done](const imap::error_code& ec, const std::string& message) {
                done(ec ? fail(describe(ec, message)) : pass());
            }));
        });
    }
}

int run_smtp_live_test(const smtp_test_config& config, const std::string& filter) {
    asio::io_context io;       // it must outlive the connections
    state st;
    st.config = config;
    st.io = &io;
    st.tag = "ashprenger-smtp-" + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());

    suite tests(io, filter, {"tls: connect", "tls: ehlo", "tls: authenticate (plain)"});
    add_tests(tests, st);
    std::cout << "SMTP live test of " << config.host << " (messages are tagged " << st.tag << ")\n" << std::endl;
    tests.start();
    io.run();
    if (!st.file_path.empty()) std::filesystem::remove(st.file_path);
    return tests.failed() ? 1 : 0;
}
