// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The commands of the IMAP client (a group of commands).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    void command::capability(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        request::process_command<request>(detail::access::session_of(conn), "", callback, std::string(const_str_capability), object::t_capability);
    }

    void command::noop(const std::shared_ptr<connection> &conn, const callback_t& callback) {
        request::process_command<request>(detail::access::session_of(conn), "", callback, std::string(const_str_noop));
    }

    void command::logout(const std::shared_ptr<connection> &conn, const callback_t& callback) {
        request::process_command<request>(detail::access::session_of(conn), "", callback, std::string(const_str_logout));
    }

    void command::login(const std::shared_ptr<connection>& conn, const std::string& name, const std::string& password,
                        const callback_t &callback) {
        if (const auto caps = capabilities_of(conn); caps && caps->has("LOGINDISABLED"))
            return request::fail_with(callback, errc::login_disabled, "The server disables LOGIN (LOGINDISABLED); use AUTHENTICATE.");
        const auto user = request::quote_name(name, callback);
        if (!user) return;
        const auto pass = request::quote(password, callback);
        if (!pass) return;
        request::process_command<request_connected>(detail::access::session_of(conn), lexis::concat({*user, *pass}), callback, std::string(const_str_login),
            object::t_capability,
            [](const std::shared_ptr<request>& self, const status::status_t status) {
                if (status == status::ok)
                    if (const auto conn = self->connection_.lock()) {
                        conn->authenticated_ = true;
                        conn->remember_login(self->name_, self->args_);     // for a reconnection
                    }
                return true;
            });
    }

    void command::id(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        id(conn, {}, callback);
    }

    // ID NIL or ID ("field" "value" ...)
    void command::id(const std::shared_ptr<connection> &conn,
        const std::vector<std::pair<id_field, std::string>> &fields, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ID")) return;
        std::string args = "NIL";
        if (!fields.empty()) {
            std::vector<std::string> items;
            items.reserve(fields.size() * 2);
            for (const auto& [field, text] : fields) {
                const auto quoted_field = request::quote_name(std::string(id_field_name(field)), callback);
                if (!quoted_field) return;
                const auto quoted_text = request::quote(text, callback);
                if (!quoted_text) return;
                items.push_back(*quoted_field);
                items.push_back(*quoted_text);
            }
            args = "(" + lexis::concat(items) + ")";
        }
        request::process_command<request>(detail::access::session_of(conn), std::move(args), callback, std::string(const_str_id), object::t_id);
    }

    void command::language(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        language(conn, std::vector<std::string>{}, callback);
    }

    void command::language(const std::shared_ptr<connection> &conn, const std::string &range, const callback_t &callback) {
        language(conn, std::vector<std::string>{range}, callback);
    }

    void command::language(const std::shared_ptr<connection> &conn, const std::vector<std::string> &ranges, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "LANGUAGE")) return;
        std::vector<std::string> args;
        for (const auto& range : ranges) {
            const auto quoted = lexis::quote(range);
            if (!quoted) return request::fail(callback, "A language range is wrong.");
            args.push_back(*quoted);
        }
        request::process_command<request>(detail::access::session_of(conn), lexis::concat(args), callback,
            std::string("LANGUAGE"), object::t_languages);
    }

    void command::enable(const std::shared_ptr<connection> &conn, const std::string &capability,
                         const callback_t &callback) {
        enable(conn, std::vector<std::string>{capability}, callback);
    }

    void command::enable(const std::shared_ptr<connection> &conn, const std::vector<std::string> &capabilities,
        const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "ENABLE", true)) return;
        if (capabilities.empty()) return request::fail(callback, "No capabilities to enable.");
        for (const auto& capability : capabilities)
            if (!lexis::is_atom(capability)) return request::fail(callback, "Invalid capability name.");
        request::process_command<request>(detail::access::session_of(conn), lexis::concat(capabilities), callback, std::string(const_str_enable), object::t_enabled);
    }

    // ======================================================================
    // The commands before the authentication
    // ======================================================================
    void command::starttls(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        const auto session = detail::access::session_of(conn);
        if (!session) return request::fail(callback, "The connection is empty.");
        if (session->tls_active())
            return request::invoke(callback, make_error_code(errc::tls_already_active), "The connection is already encrypted.", nullptr);
        if (session->security_ != security::starttls)
            return request::invoke(callback, make_error_code(errc::starttls_unsupported),
                "The connection is not made for STARTTLS (use imap::security::starttls).", nullptr);
        if (const auto caps = session->capability(); caps && !caps->has("STARTTLS"))
            return request::invoke(callback, make_error_code(errc::starttls_unsupported), "The server does not support STARTTLS.", nullptr);
        session->starttls(callback);
    }

    void command::compress(const std::shared_ptr<connection> &conn, const std::string &algorithm, const callback_t &callback) {
        const auto session = detail::access::session_of(conn);
        if (!session) return request::fail(callback, "The connection is empty.");
        if (!lexis::iequals(algorithm, "DEFLATE")) return request::fail(callback, "Only the DEFLATE compression is supported.");
        if (!require_capability(callback, capabilities_of(conn), "COMPRESS=DEFLATE")) return;
        if (session->compressed()) return request::fail_with(callback, errc::compression_active, "Compression is already active.");
        request::process_command<request_authenticated>(session, "DEFLATE", callback, std::string(const_str_compress), std::nullopt,
            [](const std::shared_ptr<request>& self, const status::status_t status) {
                if (status != status::ok) return true;
                if (const auto conn = self->connection_.lock()) {
                    if (!conn->enable_compression()) {
                        conn->disconnect();
                        self->process_status(make_error_code(errc::protocol_error), "The compression cannot be started.");
                        return false;
                    }
                }
                return true;
            });
    }

    void command::authenticate(const std::shared_ptr<connection> &conn, const auth_method method,
        const std::string &name, const std::string &secret, const callback_t &callback) {
        const auto session = detail::access::session_of(conn);
        if (!session) return request::fail(callback, "The connection is empty.");
        if (name.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos
            || secret.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos)
            return request::fail(callback, "The user name or the secret contains a line break.");
        if (const auto caps = session->capability(); caps && !has_capability(caps, auth_capability(method)))
            return request::fail_with(callback, errc::auth_method_unsupported,
                std::string("The server does not offer ") + auth_capability(method) + ".");
        if (method == auth_method::scram_sha256_plus && session->channel_binding().empty())
            return request::fail_with(callback, errc::encryption_required,
                "SCRAM-SHA-256-PLUS needs an encrypted connection.");
        session->begin_authenticate(method, name, secret, callback);
    }

    void command::authenticate_plain(const std::shared_ptr<connection> &conn, const std::string &name, const std::string &password, const callback_t &callback) {
        authenticate(conn, auth_method::plain, name, password, callback);
    }

    // The token of OAuth 2.0: user=name ^A auth=Bearer token ^A ^A
    void command::authenticate_oauth(const std::shared_ptr<connection> &conn, const std::string &name, const std::string &token, const callback_t &callback) {
        authenticate(conn, auth_method::oauth, name, token, callback);
    }

    void command::close(const std::shared_ptr<objects::folder> &folder, const callback_t& callback) {
        request::process_command<request_selected>(folder, "", callback, std::string(const_str_close), std::nullopt,
            [](const std::shared_ptr<request>& self, const status::status_t status) {
                if (status == status::ok)
                    if (const auto conn = self->connection_.lock()) conn->close_folder(self->path_);
                return true;
            });
    }

    void command::unselect(const std::shared_ptr<objects::folder> &folder, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(folder), "UNSELECT", true)) return;
        // UNSELECT only leaves the selected state: unlike CLOSE the folder stays valid
        request::process_command<request_unselect>(folder, "", callback, std::string(const_str_unselect), std::nullopt,
            [](const std::shared_ptr<request>& self, const status::status_t status) {
                if (status == status::ok)
                    if (const auto conn = self->connection_.lock()) conn->folder_unselected(self->path_);
                return true;
            });
    }
}
