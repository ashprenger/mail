// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The queue of outgoing messages: the connections, the repetitions and the pauses
//

#include <ashprenger/mail/smtp/outbox.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <random>
#include <unordered_set>
#include <vector>
#include <boost/asio.hpp>

#include <ashprenger/mail/smtp/command.h>
#include <ashprenger/mail/smtp/object_server_info.h>
#include "access.h"
#include "invoke.h"

namespace ashprenger::mail::smtp {
    namespace asio = boost::asio;

    std::chrono::steady_clock::duration retry_policy::delay(const unsigned attempt) const {
        thread_local std::mt19937 engine {std::random_device {}()};
        const double power = std::pow(factor, attempt < 2 ? 0.0 : static_cast<double>(attempt - 2));
        const double base = std::min(static_cast<double>(first_delay.count()) * power, static_cast<double>(max_delay.count()));
        const double spread = std::uniform_real_distribution<double>(0.9, 1.1)(engine);
        return std::chrono::steady_clock::duration(static_cast<std::chrono::steady_clock::rep>(base * spread));
    }

    namespace {
        auth_method choose_method(const account& where, const server_info* info) {
            if (where.method) return *where.method;
            if (info) {
                if (where.oauth) {
                    if (info->supports(auth_method::oauthbearer)) return auth_method::oauthbearer;
                    if (info->supports(auth_method::oauth)) return auth_method::oauth;
                } else {
                    if (info->supports(auth_method::scram_sha256)) return auth_method::scram_sha256;
                    if (info->supports(auth_method::cram_md5)) return auth_method::cram_md5;
                    if (info->supports(auth_method::plain)) return auth_method::plain;
                    if (info->supports(auth_method::login)) return auth_method::login;
                }
            }
            return where.oauth ? auth_method::oauth : auth_method::plain;
        }
    }

    namespace detail {
        // Everything runs on one strand
        class outbox_state : public std::enable_shared_from_this<outbox_state> {
            struct item {
                std::shared_ptr<const message> mail;
                callback_t callback;
                std::vector<std::string> recipients;    // the ones that have not got the message yet
                unsigned attempt {0};
                std::shared_ptr<send_result> result {access::make_send_result()};
            };

            struct worker {
                std::shared_ptr<connection> conn;
                bool busy {false};
                std::shared_ptr<asio::steady_timer> idle;
            };

            asio::io_context& io_context_;
            asio::strand<asio::io_context::executor_type> strand_;
            account account_;
            retry_policy retry_;
            std::vector<worker> workers_;
            std::deque<std::shared_ptr<item>> queue_;
            std::atomic<std::size_t> pending_ {0};
            std::chrono::steady_clock::duration idle_timeout_ {std::chrono::seconds(30)};
            std::optional<std::chrono::steady_clock::duration> reply_timeout_;
            bool debug_ {false};
            bool closed_ {false};

            void dispatch() {
                for (std::size_t i = 0; i < workers_.size() && !queue_.empty(); ++i) {
                    if (workers_[i].busy) continue;
                    auto next = queue_.front();
                    queue_.pop_front();
                    workers_[i].busy = true;
                    if (workers_[i].idle) workers_[i].idle->cancel();
                    run(i, next);
                }
                for (std::size_t i = 0; i < workers_.size(); ++i)
                    if (!workers_[i].busy) rest(i);
            }

            // A connection without work is closed after idle_timeout_ (at once after close())
            void rest(const std::size_t index) {
                auto& w = workers_[index];
                if (!w.conn || !w.conn->connected()) return;
                if (closed_ && pending_ == 0) {
                    command::quit(w.conn);
                    w.conn.reset();
                    return;
                }
                if (!w.idle) w.idle = std::make_shared<asio::steady_timer>(strand_);
                w.idle->expires_after(idle_timeout_);
                w.idle->async_wait([self = shared_from_this(), index, conn = w.conn](const error_code& ec) {
                    auto& worker = self->workers_[index];
                    if (ec || worker.busy || worker.conn != conn) return;
                    command::quit(worker.conn);
                    worker.conn.reset();
                });
            }

            template <typename F> auto on_strand(F&& f) {
                return [self = shared_from_this(), f = std::forward<F>(f)](auto&&... args) {
                    asio::post(self->strand_, [f, args...] { f(args...); });
                };
            }

            // The connection is open, introduced and logged in
            void ready(const std::size_t index, const std::function<void(const error_code&, const std::string&)>& next) {
                auto& w = workers_[index];
                if (w.conn && w.conn->connected() && w.conn->info() && (account_.user.empty() || w.conn->authenticated())) return next({}, {});
                if (w.conn) w.conn->disconnect();
                w.conn = connection::create(io_context_, account_.host, account_.port, account_.security,
                    account_.verify_certificate, account_.proxy);
                w.conn->allow_insecure_auth(account_.allow_insecure_auth);
                w.conn->debug(debug_);
                if (reply_timeout_) w.conn->reply_timeout(*reply_timeout_);
                const auto conn = w.conn;
                const auto self = shared_from_this();
                conn->async_connect(on_strand([self, conn, next](const error_code& ec, const std::string& text) {
                    if (ec) return next(ec, text);
                    command::start(conn, self->account_.client_name, status_lambda_t(self->on_strand([self, conn, next](const error_code& ec2, const std::string& text2) {
                        if (ec2 || self->account_.user.empty()) return next(ec2, text2);
                        const auth_method method = choose_method(self->account_, conn->info().get());
                        command::authenticate(conn, method, self->account_.user, self->account_.secret, status_lambda_t(next));
                    })));
                }));
            }

            void run(const std::size_t index, const std::shared_ptr<item>& one) {
                ++one->attempt;
                const auto self = shared_from_this();
                ready(index, on_strand([self, index, one](const error_code& ec, const std::string& text) {
                    if (ec) return self->after(index, one, ec, text, nullptr);
                    access::send_to(self->workers_[index].conn, *one->mail, one->recipients, object_lambda_t(self->on_strand(
                        [self, index, one](const error_code& ec2, const std::string& text2, const std::shared_ptr<object>& obj) {
                            self->after(index, one, ec2, text2, std::static_pointer_cast<send_result>(obj));
                        })));
                }));
            }

            void after(const std::size_t index, const std::shared_ptr<item>& one, const error_code& ec, const std::string& text,
                const std::shared_ptr<send_result>& answer) {
                workers_[index].busy = false;
                const bool can_repeat = one->attempt < retry_.attempts;

                if (answer) {
                    // The message has gone to some recipients (or all of them were refused): only the ones refused
                    // for a while are tried again
                    auto& total = *one->result;
                    for (const auto& email : answer->accepted()) access::accepted(total).push_back(email);
                    std::vector<std::string> again;
                    for (const auto& refused : answer->rejected()) {
                        if (refused.temporary() && can_repeat) again.push_back(refused.email);
                        else access::rejected(total).push_back(refused);
                    }
                    access::set_result(total, answer->message_id(), answer->size(), answer->server_text().empty() ? total.server_text() : answer->server_text());
                    one->recipients = again;
                    if (again.empty()) finish(one, ec, text);
                    else repeat(one);
                } else if (temporary(ec) && can_repeat) {
                    // The connection may be broken: the next try opens a new one
                    if (workers_[index].conn && !workers_[index].conn->connected()) workers_[index].conn.reset();
                    repeat(one);
                } else {
                    for (const auto& email : one->recipients)
                        access::rejected(*one->result).push_back({email, 0, {}, text.empty() ? ec.message() : text});
                    one->recipients.clear();
                    finish(one, ec, text);
                }
                dispatch();
            }

            void repeat(const std::shared_ptr<item>& one) {
                const auto timer = std::make_shared<asio::steady_timer>(strand_, retry_.delay(one->attempt + 1));
                timer->async_wait([self = shared_from_this(), timer, one](const error_code&) {
                    self->queue_.push_back(one);
                    self->dispatch();
                });
            }

            void finish(const std::shared_ptr<item>& one, const error_code& ec, const std::string& text) {
                --pending_;
                if (!one->result->accepted().empty()) internal::invoke<object>(one->callback, {}, text, one->result);
                else internal::invoke<object>(one->callback, ec ? ec : make_error_code(errc::no_recipient_accepted), text, one->result);
            }

        public:
            outbox_state(asio::io_context& io_context, account where, const unsigned connections, const retry_policy& retry)
                : io_context_(io_context), strand_(asio::make_strand(io_context)), account_(std::move(where)), retry_(retry),
                  workers_(std::max(1u, connections)) {}

            void send(const message& mail, const callback_t& callback) {
                if (const auto problem = mail.problem(); !problem.empty())
                    return internal::invoke<object>(callback, make_error_code(errc::invalid_argument), problem, nullptr);
                auto one = std::make_shared<item>();
                auto copy = mail;
                if (copy.message_id().empty()) copy.message_id(access::new_message_id(copy));
                one->mail = std::make_shared<const message>(std::move(copy));
                one->callback = callback;
                std::unordered_set<std::string> seen;
                for (const auto& a : mail.recipients()) {
                    auto key = a.email;
                    const auto at = key.rfind('@');
                    for (auto i = at == std::string::npos ? key.size() : at; i < key.size(); ++i)
                        key[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[i])));
                    if (seen.insert(key).second) one->recipients.push_back(a.email);
                }
                asio::post(strand_, [self = shared_from_this(), one] {
                    if (self->closed_) return internal::invoke<object>(one->callback, make_error_code(errc::not_connected), "The outbox is closed.", nullptr);
                    ++self->pending_;
                    self->queue_.push_back(one);
                    self->dispatch();
                });
            }

            [[nodiscard]] std::size_t pending() const { return pending_; }

            void configure(const std::function<void(outbox_state&)>& change) {
                asio::post(strand_, [self = shared_from_this(), change] { change(*self); });
            }

            void close() {
                configure([](outbox_state& s) {
                    s.closed_ = true;
                    s.dispatch();
                });
            }

            friend class smtp::outbox;
        };
    }

    outbox::outbox(std::shared_ptr<detail::outbox_state> state) : state_(std::move(state)) {}

    outbox::~outbox() = default;

    std::shared_ptr<outbox> outbox::create(asio::io_context& io_context, const account& where, const unsigned connections, const retry_policy& retry) {
        return std::shared_ptr<outbox>(new outbox(std::make_shared<detail::outbox_state>(io_context, where, connections, retry)));
    }

    void outbox::send(const ::ashprenger::mail::message& mail, const callback_t& callback) { state_->send(mail, callback); }
    std::size_t outbox::pending() const { return state_->pending(); }
    void outbox::idle_timeout(const std::chrono::steady_clock::duration timeout) {
        state_->configure([timeout](detail::outbox_state& s) { s.idle_timeout_ = timeout; });
    }
    void outbox::reply_timeout(const std::chrono::steady_clock::duration timeout) {
        state_->configure([timeout](detail::outbox_state& s) { s.reply_timeout_ = timeout; });
    }
    void outbox::debug(const bool on) {
        state_->configure([on](detail::outbox_state& s) { s.debug_ = on; });
    }
    void outbox::close() { state_->close(); }
}
