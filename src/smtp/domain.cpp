// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Domain API of the SMTP client on top of the raw commands.
//

#include <ashprenger/mail/smtp/domain.h>
#include <boost/asio/error.hpp>

#include <ashprenger/mail/smtp/command.h>
#include <ashprenger/mail/smtp/object_server_info.h>
#include <ashprenger/mail/smtp/object_send_result.h>
#include "invoke.h"

namespace ashprenger::mail::smtp::domain {
    namespace {
        auth_method password_method(const server_info* info) {
            if (info) {
                if (info->supports(auth_method::scram_sha256)) return auth_method::scram_sha256;
                if (info->supports(auth_method::cram_md5)) return auth_method::cram_md5;
                if (info->supports(auth_method::plain)) return auth_method::plain;
                if (info->supports(auth_method::login)) return auth_method::login;
            }
            return auth_method::plain;
        }

        auth_method oauth_method(const server_info* info) {
            if (info) {
                if (info->supports(auth_method::oauthbearer)) return auth_method::oauthbearer;
                if (info->supports(auth_method::oauth)) return auth_method::oauth;
            }
            return auth_method::oauth;
        }

        void complete(const callback_t& callback, const error_code& ec, const std::string& message) {
            internal::invoke<object>(callback, ec, message, nullptr);
        }
    }

    std::shared_ptr<connection> create_connection(boost::asio::io_context& io, const std::string& host,
        const std::optional<uint16_t> port, const connection_options& options) {
        auto conn = connection::create(io, host, port, options.protection, options.verify_certificate, options.proxy);
        if (conn) {
            conn->reply_timeout(options.reply_timeout);
            conn->data_timeout(options.data_timeout);
            conn->allow_insecure_auth(options.allow_insecure_auth);
        }
        return conn;
    }

    namespace {
        void connect_impl(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& secret,
            const callback_t& callback, const std::string& client_name, const bool oauth) {
            if (!conn) {
                complete(callback, make_error_code(errc::not_connected), "The connection is empty.");
                return;
            }
            const auto done = [callback](const error_code& ec, const std::string& message) {
                complete(callback, ec, message);
            };
            conn->async_connect([conn, user, secret, done, client_name, oauth](const error_code& ec, const std::string& message) {
                if (ec) { done(ec, message); return; }
                command::start(conn, client_name, object_lambda_t(
                    [conn, user, secret, done, oauth](const error_code& ec2, const std::string& message2, const std::shared_ptr<object>& obj) {
                        if (ec2) { done(ec2, message2); return; }
                        const auto info = std::dynamic_pointer_cast<server_info>(obj);
                        if (user.empty()) { done({}, message2); return; }
                        const auth_method method = oauth ? oauth_method(info.get()) : password_method(info.get());
                        command::authenticate(conn, method, user, secret, status_lambda_t([done](const error_code& ec3, const std::string& message3) {
                            done(ec3, message3);
                        }));
                    }));
            });
        }
    }

    void connect(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& secret,
        const callback_t& callback, const std::string& client_name) {
        connect_impl(conn, user, secret, callback, client_name, false);
    }

    void connect_oauth(const std::shared_ptr<connection>& conn, const std::string& user, const std::string& token,
        const callback_t& callback, const std::string& client_name) {
        connect_impl(conn, user, token, callback, client_name, true);
    }

    void send(const std::shared_ptr<connection>& conn, const ::ashprenger::mail::message& mail, const callback_t& callback) {
        command::send(conn, mail, callback);
    }

    void quit(const std::shared_ptr<connection>& conn, const callback_t& callback) {
        command::quit(conn, callback);
    }

    std::shared_ptr<outbox> create_outbox(boost::asio::io_context& io, const account& where,
        const unsigned connections, const retry_policy& retry) {
        smtp::account raw;
        raw.host = where.host;
        raw.port = where.port;
        raw.security = where.protection;
        raw.verify_certificate = where.verify_certificate;
        raw.allow_insecure_auth = where.allow_insecure_auth;
        raw.proxy = where.proxy;
        raw.client_name = where.client_name;
        raw.user = where.user;
        raw.secret = where.secret;
        raw.oauth = where.oauth;
        raw.method = std::nullopt;
        return outbox::create(io, raw, connections, retry);
    }

    error_kind classify(const error_code& ec) {
        if (!ec) return error_kind::none;
        if (ec == boost::asio::error::timed_out) return error_kind::timeout;
        if (ec == make_error_code(errc::invalid_argument)) return error_kind::invalid_argument;
        if (ec == make_error_code(errc::authentication_failed) || ec == make_error_code(errc::authentication_required)
            || ec == make_error_code(errc::auth_method_unsupported) || ec == make_error_code(errc::already_authenticated)
            || ec == make_error_code(errc::insecure_auth_refused) || ec == make_error_code(errc::encryption_required))
            return error_kind::authentication;
        if (ec == make_error_code(errc::no_recipient_accepted) || ec == make_error_code(errc::mailbox_unavailable)
            || ec == make_error_code(errc::user_not_local) || ec == make_error_code(errc::exceeded_storage)
            || ec == make_error_code(errc::mailbox_name_invalid))
            return error_kind::recipient_refused;
        if (ec == make_error_code(errc::message_too_big) || ec == make_error_code(errc::transaction_failed)
            || ec == make_error_code(errc::smtputf8_unsupported) || ec == make_error_code(errc::permanent_failure))
            return error_kind::message_refused;
        if (ec.category() == error_category() && temporary(ec)) return error_kind::temporary;
        if (boost::system::error_code(ec).category() == boost::asio::error::get_system_category()) return error_kind::connection;
        if (ec == boost::asio::error::connection_refused || ec == boost::asio::error::host_not_found) return error_kind::connection;
        if (ec == make_error_code(errc::not_connected)) return error_kind::connection;
        if (ec == make_error_code(errc::tls_required)) return error_kind::authentication;
        if (ec.category() == error_category() && temporary(ec)) return error_kind::temporary;
        return error_kind::unknown;
    }
}
