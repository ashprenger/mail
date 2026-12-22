// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The connection of the user: everything is done by the session inside
//

#include <ashprenger/mail/smtp/connection.h>
#include <ashprenger/mail/smtp/object_server_info.h>

#include "session.h"

namespace ashprenger::mail::smtp {
    connection::connection(std::shared_ptr<detail::session> session) : session_(std::move(session)) {}

    connection::~connection() = default;

    std::shared_ptr<connection> connection::create(boost::asio::io_context& io_context, const std::string& host,
        const std::optional<uint16_t> port, const smtp::security security, const bool verify_certificate,
        proxy_options proxy) {
        return std::shared_ptr<connection>(new connection(detail::session::create(io_context, host, port, security,
            verify_certificate, proxy)));
    }

    void connection::async_connect(const status_lambda_t& callback) { session_->async_connect(callback); }
    void connection::disconnect() { session_->disconnect(); }
    bool connection::connected() const { return session_->connected(); }
    bool connection::authenticated() const { return session_->authenticated(); }
    bool connection::tls_active() const { return session_->tls_active(); }
    smtp::security connection::security() const { return session_->security(); }
    std::shared_ptr<server_info> connection::info() const { return session_->info(); }
    void connection::reply_timeout(const std::chrono::steady_clock::duration timeout) { session_->reply_timeout(timeout); }
    void connection::data_timeout(const std::chrono::steady_clock::duration timeout) { session_->data_timeout(timeout); }
    void connection::debug(const bool on) { session_->debug(on); }
    void connection::allow_insecure_auth(const bool on) { session_->allow_insecure_auth(on); }
}
