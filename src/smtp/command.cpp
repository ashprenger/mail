// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP command implementations: EHLO/STARTTLS/AUTH, envelope and DATA/BDAT sending, RSET/QUIT and error mapping.
// Each command validates its arguments, sends the protocol lines and parses the server reply into objects.
//

#include <ashprenger/mail/smtp/command.h>

#include "access.h"
#include "session.h"

#include <algorithm>
#include <unordered_set>
#include "invoke.h"
#include "mime.h"
#include "render.h"
#include "sasl.h"

namespace ashprenger::mail::smtp {

    namespace {
        using conn_ptr = std::shared_ptr<detail::session>;
        using detail::default_reply_timeout;
        using detail::default_data_timeout;
        using detail::reply;
        using detail::from_reply;

        error_code reply_error(const reply& answer) {
            return make_error_code(answer.code >= 400 ? from_reply(answer.code) : errc::protocol_error);
        }

        bool clean(const std::string& text, const bool allow_empty = false) {
            if (text.empty()) return allow_empty;
            return text.find_first_of(std::string("\r\n\0", 3)) == std::string::npos;
        }
    }

    namespace {
    void invoke(const callback_t& callback, const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
        internal::invoke<object>(callback, ec, message, obj);
    }
    }

    // ---------------------------------------------------------------- the steps (they run inside of a task)
    void detail::access::step_ehlo(const conn_ptr& conn, const std::string& client_name, const step_t& next) {
        const auto name = client_name.empty() ? conn->default_client_name() : client_name;
        if (!clean(name) || name.find(' ') != std::string::npos) {
            next(make_error_code(errc::invalid_argument), "The name of the client is wrong.");
            return;
        }
        conn->exchange("EHLO " + name + "\r\n", [conn, next, name](const error_code& ec, const reply& answer) {
            if (ec) return next(ec, {});
            if (answer.code == 500 || answer.code == 502) {
                // An old server without the extensions (RFC 821): HELO
                return conn->exchange("HELO " + name + "\r\n", [conn, next](const error_code& ec2, const reply& answer2) {
                    if (ec2) return next(ec2, {});
                    if (answer2.code != 250) return next(reply_error(answer2), answer2.text());
                    conn->info_ = make_server_info(answer2);
                    conn->greeted_ = true;
                    next({}, answer2.text());
                });
            }
            if (answer.code != 250) return next(reply_error(answer), answer.text());
            conn->info_ = make_server_info(answer);
            conn->greeted_ = true;
            next({}, answer.text());
        });
    }

    void detail::access::step_starttls(const conn_ptr& conn, const step_t& next) {
        if (!conn->connected()) return next(make_error_code(errc::not_connected), {});
        if (conn->tls_active()) return next(make_error_code(errc::tls_already_active), {});
        if (!conn->greeted_) return next(make_error_code(errc::not_greeted), {});
        if (!conn->info_ || !conn->info_->starttls()) return next(make_error_code(errc::starttls_unsupported), {});

        conn->exchange("STARTTLS\r\n", [conn, next](const error_code& ec, const reply& answer) {
            if (ec) return next(ec, {});
            if (answer.code != 220) return next(reply_error(answer), answer.text());
            const auto text = answer.text();
            conn->upgrade_tls([next, text](const error_code& ec2) { next(ec2, text); });
        });
    }

    // ---------------------------------------------------------------- the commands
    void command::ehlo(const std::shared_ptr<connection>& connection_ptr, const std::string& client_name, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            detail::access::step_ehlo(conn, client_name, [=](const error_code& ec, const std::string& message) {
                done();
                invoke(callback, ec, message, ec ? nullptr : conn->info_);
            });
        });
    }

    void command::start(const std::shared_ptr<connection>& connection_ptr, const std::string& client_name, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            const auto finish = [=](const error_code& ec, const std::string& message) {
                done();
                invoke(callback, ec, message, ec ? nullptr : conn->info_);
            };

            detail::access::step_ehlo(conn, client_name, [=](const error_code& ec, const std::string& message) {
                if (ec || conn->security_ != security::starttls || conn->tls_active()) return finish(ec, message);
                detail::access::step_starttls(conn, [=](const error_code& ec2, const std::string& message2) {
                    if (ec2) return finish(ec2, message2);
                    detail::access::step_ehlo(conn, client_name, finish);
                });
            });
        });
    }

    void command::starttls(const std::shared_ptr<connection>& connection_ptr, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            detail::access::step_starttls(conn, [=](const error_code& ec, const std::string& message) {
                done();
                invoke(callback, ec, message, nullptr);
            });
        });
    }

    void command::authenticate(const std::shared_ptr<connection>& connection_ptr, const auth_method method, const std::string& user, const std::string& secret, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        if (!clean(user) || !clean(secret))
            return invoke(callback, make_error_code(errc::invalid_argument), "The user name or the password is empty or has a line break.", nullptr);
        // A password must not go in plain text: security::starttls means that start() has to be called first
        if (conn->security() == security::starttls && !conn->tls_active())
            return invoke(callback, make_error_code(errc::encryption_required), {}, nullptr);
        // security::none is a conscious choice, but the user has to say it out loud: the password goes in the open
        if (conn->security() == security::none && !conn->allow_insecure_auth())
            return invoke(callback, make_error_code(errc::insecure_auth_refused), {}, nullptr);

        conn->enqueue([=](const std::function<void()>& done) {
            const auto finish = [=](const error_code& ec, const std::string& message) {
                if (!ec) conn->authenticated_ = true;
                done();
                invoke(callback, ec, message, nullptr);
            };
            // The last reply of the dialogue must be 235
            const auto final_reply = [finish](const error_code& ec, const reply& answer) {
                if (ec) return finish(ec, {});
                if (answer.code != 235) return finish(reply_error(answer), answer.text());
                finish({}, answer.text());
            };
            // The client stops the dialogue ("*", RFC 4954) when the server has sent something wrong
            const auto cancel = [conn, finish](const errc code, const std::string& message) {
                conn->exchange("*\r\n", [finish, code, message](const error_code&, const reply&) { finish(make_error_code(code), message); });
            };
            const auto send = [conn](const std::string& text, const auto& next, const bool secret = false) {
                conn->exchange(text, next, std::nullopt, secret);
            };

            if (!conn->connected()) return finish(make_error_code(errc::not_connected), {});
            if (!conn->greeted_) return finish(make_error_code(errc::not_greeted), {});
            if (conn->authenticated_) return finish(make_error_code(errc::already_authenticated), {});
            if (!conn->info_ || !conn->info_->supports(method)) return finish(make_error_code(errc::auth_method_unsupported), {});

            switch (method) {
                case auth_method::plain:
                    send("AUTH PLAIN " + mime::base64_encode(sasl::plain(user, secret)) + "\r\n", final_reply, true);
                    break;
                case auth_method::login:
                    send("AUTH LOGIN\r\n", [=](const error_code& ec, const reply& answer) {
                        if (ec) return finish(ec, {});
                        if (answer.code != 334) return finish(reply_error(answer), answer.text());
                        send(mime::base64_encode(user) + "\r\n", [=](const error_code& ec2, const reply& answer2) {
                            if (ec2) return finish(ec2, {});
                            if (answer2.code != 334) return finish(reply_error(answer2), answer2.text());
                            send(mime::base64_encode(secret) + "\r\n", final_reply, true);
                        }, true);
                    });
                    break;
                case auth_method::oauth:
                case auth_method::oauthbearer: {
                    const bool bearer = method == auth_method::oauthbearer;
                    send(std::string(bearer ? "AUTH OAUTHBEARER " : "AUTH XOAUTH2 ")
                        + mime::base64_encode(bearer ? sasl::oauthbearer(user, secret) : sasl::xoauth2(user, secret)) + "\r\n",
                        [=](const error_code& ec, const reply& answer) {
                            if (answer.code != 334 || ec) return final_reply(ec, answer);
                            // The server describes the error in a challenge; the answer makes it end the dialogue:
                            // an empty line for XOAUTH2, "\x01" for OAUTHBEARER (RFC 7628)
                            send(bearer ? mime::base64_encode("\x01") + "\r\n" : std::string("\r\n"), final_reply);
                        }, true);
                    break;
                }
                case auth_method::cram_md5:
                    send("AUTH CRAM-MD5\r\n", [=](const error_code& ec, const reply& answer) {
                        if (ec) return finish(ec, {});
                        if (answer.code != 334) return finish(reply_error(answer), answer.text());
                        const auto challenge = mime::base64_decode(answer.text());
                        if (!challenge) return cancel(errc::protocol_error, answer.text());
                        send(mime::base64_encode(sasl::cram_md5(user, secret, *challenge)) + "\r\n", final_reply, true);
                    });
                    break;
                case auth_method::scram_sha256: {
                    const auto scram = std::make_shared<sasl::scram_sha256>(user, secret);
                    send("AUTH SCRAM-SHA-256 " + mime::base64_encode(scram->first()) + "\r\n", [=](const error_code& ec, const reply& answer) {
                        if (ec) return finish(ec, {});
                        if (answer.code != 334) return finish(reply_error(answer), answer.text());
                        const auto server_first = mime::base64_decode(answer.text());
                        const auto client_final = server_first ? scram->final(*server_first) : std::nullopt;
                        if (!client_final) return cancel(errc::authentication_failed, "The first message of the server is wrong.");
                        send(mime::base64_encode(*client_final) + "\r\n", [=](const error_code& ec2, const reply& answer2) {
                            if (ec2) return finish(ec2, {});
                            if (answer2.code == 235) {
                                // The server must prove that it knows the password (334 with "v="); without it the
                                // session cannot be trusted
                                conn->disconnect();
                                return finish(make_error_code(errc::protocol_error), "The server has not proved that it knows the password.");
                            }
                            if (answer2.code != 334) return finish(reply_error(answer2), answer2.text());
                            const auto server_final = mime::base64_decode(answer2.text());
                            if (!server_final || !scram->verify(*server_final))
                                return cancel(errc::authentication_failed, "The server has not proved that it knows the password.");
                            send("\r\n", final_reply);
                        }, true);
                    }, true);
                    break;
                }
            }
        });
    }

    // ---------------------------------------------------------------- sending of a message
    namespace {
        // xtext of RFC 3461: '+', '=' and the characters that are not printable become "+XX"
        std::string xtext(const std::string& text) {
            static constexpr char digits[] = "0123456789ABCDEF";
            std::string result;
            for (const char ch : text) {
                const auto c = static_cast<unsigned char>(ch);
                if (c < 33 || c > 126 || c == '+' || c == '=') result.append({'+', digits[c >> 4], digits[c & 15]});
                else result.push_back(ch);
            }
            return result;
        }

        bool ascii(const std::string& text) {
            return std::ranges::all_of(text, [](const char c) { return static_cast<unsigned char>(c) < 0x80; });
        }

    }

    namespace detail {
        // One sending: it runs inside of a task of the session
        struct send_job : std::enable_shared_from_this<send_job> {
            conn_ptr conn;
            std::shared_ptr<const message> mail;
            std::vector<std::string> recipients;    // as the user gave them
            std::vector<std::string> envelope;      // as they go to RCPT TO
            callback_t callback;
            std::function<void()> done;

            detail::rendered text;
            std::shared_ptr<send_result> result = detail::access::make_send_result();
            std::unique_ptr<detail::data_reader> reader;
            bool line_start {true};                 // dot-stuffing of DATA: the block begins a line
            std::uint64_t sent {0};

            // With errc::no_recipient_accepted the result goes too: it has the refused recipients
            void fail(const error_code& ec, const std::string& message) {
                done();
                invoke(callback, ec, message, ec == errc::no_recipient_accepted ? result : nullptr);
            }

            // A transaction that has been started is cancelled before the next command can come
            void fail_after_reset(const error_code& ec, const std::string& message) {
                auto self = shared_from_this();
                conn->exchange("RSET\r\n", [self, ec, message](const error_code&, const reply&) { self->fail(ec, message); });
            }

            // The server has answered DATA with 354, but the message must not go: an empty message is ended (RFC 2920)
            void abort_data(const error_code& ec, const std::string& message) {
                auto self = shared_from_this();
                conn->exchange(".\r\n", [self, ec, message](const error_code&, const reply&) { self->fail_after_reset(ec, message); });
            }

            void succeed(const reply& answer) {
                access::set_result(*result, text.message_id, text.size, answer.text());
                done();
                invoke(callback, {}, answer.text(), result);
            }

            void start() {
                if (!conn->connected()) return fail(make_error_code(errc::not_connected), {});
                // security::starttls means that the traffic must be encrypted: a message is not sent in plain text. This
                // is checked before the greeting: a user who has called ehlo() instead of start() must hear about the
                // missing encryption (the password and the message would go in the open), not about the state.
                if (conn->security_ == security::starttls && !conn->tls_active()) return fail(make_error_code(errc::encryption_required), {});
                if (!conn->greeted_) return fail(make_error_code(errc::not_greeted), {});
                const auto& info = conn->info_;
                const auto has = [&info](const char* name) { return info && info->has(name); };

                const auto sender = mail->envelope_from() ? *mail->envelope_from() : mail->from()->email;
                bool utf8 = detail::needs_utf8(sender);
                for (const auto& email : recipients) utf8 = utf8 || detail::needs_utf8(email);
                for (const auto& a : mail->to()) utf8 = utf8 || detail::needs_utf8(a.email);
                for (const auto& a : mail->cc()) utf8 = utf8 || detail::needs_utf8(a.email);
                for (const auto& a : mail->reply_to()) utf8 = utf8 || detail::needs_utf8(a.email);
                if (utf8 && !has("SMTPUTF8")) return fail(make_error_code(errc::smtputf8_unsupported), {});

                text = detail::access::render(*mail, {.eight_bit = has("8BITMIME") || utf8, .utf8 = utf8, .date = {}, .fixed_boundaries = false});
                if (!text.problem.empty()) return fail(make_error_code(errc::invalid_argument), text.problem);
                const auto limit = info ? info->size_limit() : std::nullopt;
                if (limit && text.size > *limit) return fail(make_error_code(errc::message_too_big), {});

                const bool dsn = has("DSN") && mail->delivery_status();
                std::string mail_from = "MAIL FROM:<" + (sender.empty() ? std::string() : *detail::envelope_address(sender, utf8)) + ">";
                if (has("SIZE")) mail_from += " SIZE=" + std::to_string(text.size);
                if (text.eight_bit && has("8BITMIME")) mail_from += " BODY=8BITMIME";
                if (utf8) mail_from += " SMTPUTF8";
                if (dsn) {
                    mail_from += mail->delivery_status()->full_message ? " RET=FULL" : " RET=HDRS";
                    if (!mail->delivery_status()->envelope_id.empty()) mail_from += " ENVID=" + xtext(mail->delivery_status()->envelope_id);
                }
                mail_from += "\r\n";

                std::vector<std::string> rcpt;
                for (const auto& email : recipients) {
                    const auto address = *detail::envelope_address(email, utf8);
                    envelope.push_back(address);
                    std::string line = "RCPT TO:<" + address + ">";
                    if (dsn) {
                        const auto notify = mail->delivery_status()->notify;
                        std::string list;
                        if (notify & dsn::success) list += ",SUCCESS";
                        if (notify & dsn::failure) list += ",FAILURE";
                        if (notify & dsn::delay) list += ",DELAY";
                        line += " NOTIFY=" + (list.empty() ? std::string("NEVER") : list.substr(1));
                        if (ascii(email)) line += " ORCPT=rfc822;" + xtext(email);
                    }
                    rcpt.push_back(line + "\r\n");
                }

                auto self = shared_from_this();
                const bool chunking = has("CHUNKING");
                if (has("PIPELINING")) {
                    // MAIL, all RCPT and DATA go at once (RFC 2920); the replies come in the same order
                    std::string batch = mail_from;
                    for (const auto& line : rcpt) batch += line;
                    if (!chunking) batch += "DATA\r\n";
                    const auto count = 1 + rcpt.size() + (chunking ? 0 : 1);
                    conn->exchange(batch, [self, count](const error_code& ec, const reply&) {
                        if (ec) return self->fail(ec, {});
                        self->read_replies(std::make_shared<std::vector<reply>>(), count);
                    }, std::nullopt, false, false);
                    return;
                }

                // One command after another
                conn->exchange(mail_from, [self, rcpt, chunking](const error_code& ec, const reply& answer) {
                    if (ec) return self->fail(ec, {});
                    if (answer.code != 250) return self->fail(reply_error(answer), answer.text());
                    self->next_recipient(std::make_shared<std::vector<std::string>>(rcpt), 0, chunking);
                });
            }

            void read_replies(const std::shared_ptr<std::vector<reply>>& replies, const std::size_t count) {
                if (replies->size() == count) return pipelined(*replies);
                auto self = shared_from_this();
                conn->exchange({}, [self, replies, count](const error_code& ec, const reply& answer) {
                    if (ec) return self->fail(ec, {});
                    replies->push_back(answer);
                    self->read_replies(replies, count);
                });
            }

            // The reply to RCPT TO; false if the session must stop (421)
            bool recipient_reply(const std::size_t index, const reply& answer) {
                if (answer.code == 250 || answer.code == 251)
                    detail::access::accepted(*result).push_back(recipients[index]);
                else if (answer.code == 421)
                    return false;
                else
                    detail::access::rejected(*result).push_back({recipients[index], answer.code, answer.status(), answer.text()});
                return true;
            }

            error_code nobody_error(std::string& message) const {
                const auto& first = result->rejected().front();
                message = first.email + ": " + first.reason;
                return make_error_code(errc::no_recipient_accepted);
            }

            void pipelined(const std::vector<reply>& replies) {
                const bool with_data = replies.size() > recipients.size() + 1;
                const bool data_open = with_data && replies.back().code == 354;
                const auto stop = [&](const error_code& ec, const std::string& message) {
                    if (data_open) abort_data(ec, message);
                    else fail_after_reset(ec, message);
                };
                if (replies.front().code != 250) return stop(reply_error(replies.front()), replies.front().text());
                for (std::size_t i = 0; i < recipients.size(); ++i)
                    if (!recipient_reply(i, replies[i + 1])) return fail(reply_error(replies[i + 1]), replies[i + 1].text());
                if (result->accepted().empty()) {
                    std::string message;
                    const auto ec = nobody_error(message);
                    return stop(ec, message);
                }
                if (!with_data) return send_chunk();
                if (!data_open) return fail_after_reset(reply_error(replies.back()), replies.back().text());
                send_data();
            }

            void next_recipient(const std::shared_ptr<std::vector<std::string>>& rcpt, const std::size_t index, const bool chunking) {
                auto self = shared_from_this();
                if (index == rcpt->size()) {
                    if (result->accepted().empty()) {
                        std::string message;
                        const auto ec = nobody_error(message);
                        return fail_after_reset(ec, message);
                    }
                    if (chunking) return send_chunk();
                    return conn->exchange("DATA\r\n", [self](const error_code& ec, const reply& answer) {
                        if (ec) return self->fail(ec, {});
                        if (answer.code != 354) return self->fail_after_reset(reply_error(answer), answer.text());
                        self->send_data();
                    });
                }
                conn->exchange((*rcpt)[index], [self, rcpt, index, chunking](const error_code& ec, const reply& answer) {
                    if (ec) return self->fail(ec, {});
                    if (!self->recipient_reply(index, answer)) return self->fail(reply_error(answer), answer.text());
                    self->next_recipient(rcpt, index + 1, chunking);
                });
            }

            // DATA: the blocks go one after another, a point at the beginning of a line is doubled, a line with a
            // point ends the message
            void send_data() {
                if (!reader) reader = std::make_unique<detail::data_reader>(text);
                std::string block, problem;
                auto self = shared_from_this();
                if (!reader->next(block, problem)) {
                    if (!problem.empty()) {
                        // The server is waiting for the data: the transaction cannot be cancelled in another way
                        conn->disconnect();
                        return fail(make_error_code(errc::invalid_argument), problem);
                    }
                    return conn->exchange(".\r\n", [self](const error_code& ec, const reply& answer) {
                        if (ec) return self->fail(ec, {});
                        if (answer.code != 250) return self->fail(reply_error(answer), answer.text());
                        self->succeed(answer);
                    }, conn->data_timeout_);
                }
                std::string stuffed;
                stuffed.reserve(block.size() + 64);
                for (const char c : block) {
                    if (line_start && c == '.') stuffed.push_back('.');
                    stuffed.push_back(c);
                    line_start = c == '\n';
                }
                conn->exchange(stuffed, [self](const error_code& ec, const reply&) {
                    if (ec) return self->fail(ec, {});
                    self->send_data();
                }, std::nullopt, true, false);
            }

            // BDAT (CHUNKING, RFC 3030): the blocks go as they are, each with its size; the server answers each one
            void send_chunk() {
                if (!reader) reader = std::make_unique<detail::data_reader>(text);
                std::string block, problem;
                if (!reader->next(block, problem))
                    return fail_after_reset(make_error_code(errc::invalid_argument), problem.empty() ? "The message is empty." : problem);
                sent += block.size();
                const bool last = sent >= text.size;
                auto self = shared_from_this();
                conn->exchange("BDAT " + std::to_string(block.size()) + (last ? " LAST" : "") + "\r\n" + block,
                    [self, last](const error_code& ec, const reply& answer) {
                        if (ec) return self->fail(ec, {});
                        if (answer.code != 250) return self->fail_after_reset(reply_error(answer), answer.text());
                        if (last) self->succeed(answer);
                        else self->send_chunk();
                    }, last ? std::optional(conn->data_timeout_) : std::nullopt, true);
            }
        };
    }

    void command::send(const std::shared_ptr<connection>& connection_ptr, const ::ashprenger::mail::message& mail, const callback_t& callback) {
        std::vector<std::string> recipients;
        std::unordered_set<std::string> seen;
        for (const auto& a : mail.recipients()) {
            // The same address in another case of the domain is the same address
            auto key = a.email;
            const auto at = key.rfind('@');
            for (auto i = at == std::string::npos ? key.size() : at; i < key.size(); ++i)
                key[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[i])));
            if (seen.insert(key).second) recipients.push_back(a.email);
        }
        detail::access::send_to(connection_ptr, mail, recipients, callback);
    }

    void detail::access::send_to(const std::shared_ptr<connection>& connection_ptr, const ::ashprenger::mail::message& mail, const std::vector<std::string>& recipients,
        const callback_t& callback) {
        const auto conn = session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        if (const auto problem = mail.problem(); !problem.empty())
            return invoke(callback, make_error_code(errc::invalid_argument), problem, nullptr);
        if (recipients.empty()) return invoke(callback, make_error_code(errc::invalid_argument), "There is no recipient.", nullptr);

        // The message is copied at once: the user may change it later
        const auto copy = std::make_shared<const message>(mail);
        conn->enqueue([=](const std::function<void()>& done) {
            const auto job = std::make_shared<send_job>();
            job->conn = conn;
            job->mail = copy;
            job->recipients = recipients;
            job->callback = callback;
            job->done = done;
            job->start();
        });
    }

    void command::noop(const std::shared_ptr<connection>& connection_ptr, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            conn->exchange("NOOP\r\n", [=](const error_code& ec, const reply& answer) {
                done();
                invoke(callback, ec ? ec : answer.code == 250 ? error_code() : reply_error(answer), answer.text(), nullptr);
            });
        });
    }

    void command::reset(const std::shared_ptr<connection>& connection_ptr, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            conn->exchange("RSET\r\n", [=](const error_code& ec, const reply& answer) {
                done();
                invoke(callback, ec ? ec : answer.code == 250 ? error_code() : reply_error(answer), answer.text(), nullptr);
            });
        });
    }

    void command::quit(const std::shared_ptr<connection>& connection_ptr, const callback_t& callback)  {
        const auto conn = detail::access::session_of(connection_ptr);
        if (!conn) return invoke(callback, make_error_code(errc::not_connected), "The connection is empty.", nullptr);
        conn->enqueue([=](const std::function<void()>& done) {
            conn->exchange("QUIT\r\n", [=](const error_code& ec, const reply& answer) {
                conn->disconnect();
                done();
                invoke(callback, ec ? ec : answer.code == 221 ? error_code() : reply_error(answer), answer.text(), nullptr);
            });
        });
    }
}

namespace ashprenger::mail::smtp {
    std::shared_ptr<detail::session> detail::access::session_of(const std::shared_ptr<connection>& conn) {
        return conn ? conn->session_ : nullptr;
    }
}
