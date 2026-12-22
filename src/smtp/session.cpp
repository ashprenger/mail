// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP session state machine: a serialized queue of commands, one reply reader per command and the TLS upgrade.
// All socket/timer handlers run on one io_context strand; connection and outbox share this session.
//

#include "session.h"
#include "proxy_convert.h"

#include "logger.h"
#include <istream>

namespace ashprenger::mail::smtp::detail {

    // One command that waits for the reply
    struct session::pending : timed_object {
        pending(const asio::any_io_executor& executor, reply_cb_t cb, std::weak_ptr<session> conn)
            : timed_object(executor), callback(std::move(cb)), connection_(std::move(conn)) {}

        reply_cb_t callback;
        reply answer;
        std::atomic<bool> finished {false};
        std::weak_ptr<session> connection_;

        void on_timeout() override {
            if (const auto conn = connection_.lock())
                conn->finish(std::static_pointer_cast<pending>(shared_from_this()), asio::error::timed_out);
        }
    };

    session::session(asio::io_context& io_context, const std::string& host, const uint16_t port,
        const smtp::security security, const bool verify_certificate, streams::proxy_options proxy)
        : io_context_(io_context), host_(host), port_(port), proxy_(std::move(proxy)), security_(security) {
        streams::tls_options options;
        options.verify = verify_certificate;
        const auto mode = security == smtp::security::tls ? streams::tls_mode::implicit_tls
            : security == smtp::security::starttls ? streams::tls_mode::starttls : streams::tls_mode::plain;
        stream_ = streams::tcp_stream::create(io_context, host_, port_, mode, std::move(options));
        stream_->set_max_line(max_reply_line);
        if (!verify_certificate && mode != streams::tls_mode::plain)
            internal::log(log_level::warning, "smtp", "The certificate of " + host + " is not checked.");
    }

    session::~session() = default;

    std::shared_ptr<session> session::create(asio::io_context& io_context, const std::string& host,
        const std::optional<uint16_t> port, const smtp::security security, const bool verify_certificate,
        const ashprenger::mail::proxy_options& proxy) {
        const uint16_t default_port = security == smtp::security::tls ? 465 : security == smtp::security::starttls ? 587 : 25;
        // ReSharper disable once CppSmartPointerVsMakeFunction
        return std::shared_ptr<session>(new session(io_context, host, port.value_or(default_port), security,
            verify_certificate, internal::to_stream_proxy(proxy)));
    }

    void session::log(const std::string_view direction, const std::string_view text, const bool secret) const {
        if (!debug_) return;
        // Of "AUTH PLAIN <secret>" the name of the way is shown; the other secret lines not at all
        internal::log_dialogue("smtp", direction, text, secret, text.starts_with("AUTH ") ? 2 : 0);
    }

    // ---------------------------------------------------------------- the tasks
    // Commands are executed one after another: enqueue appends a task and starts it when the queue was empty.
    void session::enqueue(task_t task) {
        {
            std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(task));
            if (running_) return;
            running_ = true;
        }
        asio::post(stream_->get_executor(), [self = shared_from_this()] { self->run_next(); });
    }

    // Starts the next queued task after the previous command has completed.
    void session::run_next() {
        task_t task;
        {
            std::lock_guard lock(mutex_);
            if (tasks_.empty()) {
                running_ = false;
                return;
            }
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }

        const auto called = std::make_shared<std::atomic<bool>>(false);
        task([self = shared_from_this(), called] {
            if (called->exchange(true)) return;
            asio::post(self->stream_->get_executor(), [self] { self->run_next(); });
        });
    }

    // ---------------------------------------------------------------- the dialogue
    // Sends one protocol line (or a multi-line block) and waits for the matching reply with the configured timeout.
    void session::exchange(const std::string& text, const reply_cb_t& callback, const std::optional<std::chrono::steady_clock::duration> timeout,
        const bool secret, const bool read) {
        if (!stream_->connected()) {
            asio::post(stream_->get_executor(), [callback] { callback(asio::error::not_connected, {}); });
            return;
        }

        const auto request = std::make_shared<pending>(stream_->get_executor(), callback, weak_from_this());
        request->start_timer(timeout.value_or(reply_timeout_));

        if (text.empty()) {
            read_reply(request);
            return;
        }

        log("C:", text, secret);
        stream_->async_write(std::make_shared<const std::string>(text), [self = shared_from_this(), request, read](const error_code& ec, std::size_t) {
            if (ec || !read) self->finish(request, ec);
            else self->read_reply(request);
        });
    }

    void session::read_reply(const std::shared_ptr<pending>& request) {
        stream_->async_read_until("\r\n", [self = shared_from_this(), request](const error_code& ec, const std::size_t bytes_read) {
            if (request->finished) return;
            if (ec) {
                self->finish(request, ec);
                return;
            }

            std::string line = self->stream_->take(bytes_read);
            line.resize(line.size() - 2);       // without CRLF
            self->log("S:", line);

            const auto parsed = parse_reply_line(line);
            if (!parsed || (request->answer.code != 0 && parsed->code != request->answer.code) || request->answer.lines.size() >= max_reply_lines) {
                self->disconnect();
                self->finish(request, make_error_code(errc::protocol_error));
                return;
            }

            request->answer.code = parsed->code;
            request->answer.lines.push_back(parsed->text);
            if (parsed->last) self->finish(request, {});
            else self->read_reply(request);
        });
    }

    void session::finish(const std::shared_ptr<pending>& request, const error_code& ec) {
        if (request->finished.exchange(true)) return;
        request->stop_timer();
        // After a time-out the replies are out of step with the commands, the connection cannot be used any more
        if (ec == asio::error::timed_out) disconnect();

        const auto callback = std::move(request->callback);
        callback(ec, request->answer);
    }

    // Performs the STARTTLS handshake on the stream; the session resumes command processing in the callback.
    void session::upgrade_tls(const std::function<void(const error_code&)>& callback) {
        if (stream_->available() > 0) {
            // The server has sent something before the handshake: it could be an attack, the data is not encrypted
            disconnect();
            asio::post(stream_->get_executor(), [callback] { callback(make_error_code(errc::protocol_error)); });
            return;
        }
        stream_->async_upgrade_tls([self = shared_from_this(), callback](const error_code& ec) {
            if (!ec) {
                self->tls_ = true;
                self->info_.reset();
                self->greeted_ = false;
            } else
                self->disconnect();
            callback(ec);
        });
    }

    // ---------------------------------------------------------------- the interface
    void session::async_connect(const status_lambda_t& callback) {
        enqueue([self = shared_from_this(), callback](const std::function<void()>& done) {
            self->greeted_ = false;
            self->authenticated_ = false;
            self->tls_ = self->security_ == smtp::security::tls;
            self->info_.reset();

            streams::async_connect_proxy(self->stream_, self->host_, self->port_, self->proxy_,
                [self, callback, done](const error_code& ec, const asio::ip::tcp::endpoint&) {
                if (ec) {
                    if (callback) callback(ec, {});
                    done();
                    return;
                }

                self->exchange({}, [self, callback, done](const error_code& ec2, const reply& answer) {
                    error_code result = ec2;
                    if (!result && answer.code != 220) {
                        result = make_error_code(answer.code >= 400 ? from_reply(answer.code) : errc::protocol_error);
                        self->disconnect();
                    }
                    if (callback) callback(result, answer.text());
                    done();
                });
            });
        });
    }

    void session::disconnect() {
        stream_->disconnect();
        greeted_ = false;
        authenticated_ = false;
    }

    bool session::connected() const { return stream_->connected(); }
    bool session::authenticated() const { return authenticated_; }
    bool session::tls_active() const { return tls_; }
    smtp::security session::security() const { return security_; }
    std::shared_ptr<server_info> session::info() const { return info_; }
    void session::debug(const bool on) { debug_ = on; }
    void session::allow_insecure_auth(const bool on) { insecure_auth_allowed_ = on; }
    bool session::allow_insecure_auth() const { return insecure_auth_allowed_; }
    void session::reply_timeout(const std::chrono::steady_clock::duration timeout) { reply_timeout_ = timeout; }
    void session::data_timeout(const std::chrono::steady_clock::duration timeout) { data_timeout_ = timeout; }

    std::string session::default_client_name() const {
        const auto endpoint = stream_->local_endpoint();
        if (!endpoint) return "localhost";
        const auto address = endpoint->address();
        if (address.is_v6()) {
            if (address.to_v6().is_v4_mapped()) return "[" + asio::ip::make_address_v4(asio::ip::v4_mapped, address.to_v6()).to_string() + "]";
            return "[IPv6:" + address.to_string() + "]";
        }
        return "[" + address.to_string() + "]";
    }
}
