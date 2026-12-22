// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The connection of the user: everything is done by the session inside
//

#include <ashprenger/mail/imap/connection.h>
#include <ashprenger/mail/imap/object_capability.h>

#include "session.h"

namespace ashprenger::mail::imap {
    connection::connection(std::shared_ptr<detail::session> session, const security protection) : session_(std::move(session)), security_(protection) {}

    connection::~connection() = default;

    std::shared_ptr<connection> connection::create(boost::asio::io_context& io_context, const std::string& host,
        const std::optional<uint16_t> port, const bool ssl, const bool verify_certificate, proxy_options proxy) {
        return create(io_context, host, port, ssl ? security::tls : security::none, verify_certificate, proxy);
    }

    std::shared_ptr<connection> connection::create(boost::asio::io_context& io_context, const std::string& host,
        const std::optional<uint16_t> port, const security security, const bool verify_certificate, proxy_options proxy) {
        return std::shared_ptr<connection>(new connection(detail::session::create(io_context, host, port, security,
            verify_certificate, proxy), security));
    }

    void connection::async_connect(const status_lambda_t& callback) { session_->async_connect(callback); }
    void connection::disconnect() { session_->disconnect(); }
    bool connection::tls_active() const { return session_->tls_active(); }
    security connection::protection() const { return security_; }
    void connection::reconnect(const status_lambda_t& callback) { session_->reconnect(callback); }
    void connection::auto_reconnect(const bool on, const status_lambda_t& on_reconnected) { session_->auto_reconnect(on, on_reconnected); }
    void connection::command_timeout(const std::chrono::steady_clock::duration timeout) { session_->command_timeout(timeout); }
    std::chrono::steady_clock::duration connection::command_timeout() const { return session_->command_timeout(); }
    void connection::auto_idle(const bool on) { session_->auto_idle(on); }
    bool connection::auto_idle() const { return session_->auto_idle(); }
    void connection::on_disconnected(disconnect_callback_t callback) { session_->on_disconnected(std::move(callback)); }
    void connection::on_bye(bye_callback_t callback) { session_->on_bye(std::move(callback)); }
    subscription connection::subscribe_disconnected(disconnect_callback_t callback) { return session_->subscribe_disconnected(std::move(callback)); }
    subscription connection::subscribe_bye(bye_callback_t callback) { return session_->subscribe_bye(std::move(callback)); }
    void connection::on_untagged(untagged_callback_t callback) { session_->on_untagged(std::move(callback)); }
    subscription connection::subscribe_untagged(untagged_callback_t callback) { return session_->subscribe_untagged(std::move(callback)); }
    subscription connection::subscribe_reconnected(std::function<void()> callback) { return session_->subscribe_reconnected(std::move(callback)); }
    bool connection::connected() const { return session_->connected(); }
    bool connection::authenticated() const { return session_->authenticated(); }
    std::shared_ptr<objects::capability> connection::capability() const { return session_->capability(); }
    char connection::separator() const { return session_->separator(); }
    void connection::separator(const char sep) { session_->separator(sep); }
    void connection::debug(const bool on) { session_->debug(on); }
}
