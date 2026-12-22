// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// A command on its way to the server and back
//

#include <utility>
#include <boost/asio/system_executor.hpp>

#include <ashprenger/mail/imap/object_capability.h>
#include <ashprenger/mail/imap/object_folder.h>

#include "access.h"
#include "keywords.h"
#include "request.h"
#include "session.h"
#include "invoke.h"

namespace ashprenger::mail::imap::detail {
    namespace {
        std::string status_message(const lexis::parsed& status) {
            if (const auto* text = status.get_if<std::string>(lexis::arg_t::text)) return *text;
            return {};
        }

        const lexis::text_code* status_code(const lexis::parsed& status) {
            return status.get_if<lexis::text_code>(lexis::arg_t::resp_text_code);
        }

        status::status_t to_status(const lexis::response_type type) {
            switch (type) {
                case lexis::response_type::ok: return status::ok;
                case lexis::response_type::no: return status::no;
                default: return status::bad;
            }
        }

        error_code make_error(const lexis::parsed& status) {
            if (status.type == lexis::response_type::ok) {
                if (const auto* code = status_code(status)) {
                    if (code->name == "MODIFIED") return make_error_code(errc::modified);
                    if (code->name == "NOUPDATE") return make_error_code(errc::no_update);
                }
                return {};
            }

            if (const auto* code = status_code(status))
                if (const auto it = response_errors.find(code->name); it != response_errors.end())
                    return make_error_code(it->second);

            return make_error_code(status.type == lexis::response_type::no ? errc::no : errc::bad);
        }
    }

    // ======================================================================
    // Processing of the response
    // ======================================================================
    std::string request::name() const {
        return name_;
    }

    void request::invoke(const callback_t& callback, const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj) {
        internal::invoke<object>(callback, ec, message, obj);
    }

    void request::fail(const callback_t& callback, const std::string& message) {
        invoke(callback, make_error_code(errc::invalid_argument), message, nullptr);
    }

    bool request::on_continuation(const std::shared_ptr<lexis::line_t>&) {
        return false;
    }

    void request::send_secret_line(const std::string& text) {
        if (const auto conn = connection_.lock())
            conn->async_write(text, true);
    }

    void request::process_status(const error_code& ec, const std::string& message) {
        const auto callback = std::exchange(callback_, status_lambda_t(nullptr)); // the callback is called only once
        invoke(callback, ec, message, object_);
    }

    bool request::process(const status::status_t status) {
        if (process_lambda_)
            return process_lambda_(std::dynamic_pointer_cast<request>(shared_from_this()), status);
        return true;
    }

    void request::on_timeout() {
        const auto conn = connection_.lock();
        process_status(make_error_code(errc::timeout), "The command has timed out.");
        if (conn)
            boost::asio::post(conn->strand_, [conn, generation = conn->generation_.load()]() {
                conn->command_timed_out(generation);
            });
    }

    void request::on_clear() {
        process_status(boost::asio::error::operation_aborted);
    }

    void request::process_response(const lexis::response_t& response) {
        if (response.empty() || !response.back()) {
            process_status(make_error_code(errc::protocol_error), "Empty response.");
            return;
        }

        // The last line is the tagged status: OK, NO or BAD
        auto parsed_status = lexis::parse(*response.back());
        using rt = lexis::response_type;
        if (!parsed_status || (parsed_status->type != rt::ok && parsed_status->type != rt::no && parsed_status->type != rt::bad)) {
            process_status(make_error_code(errc::protocol_error), "Invalid status line.");
            return;
        }

        status_line_ = std::move(*parsed_status);
        data_.clear();
        data_.reserve(response.size() - 1);
        for (std::size_t i = 0; i + 1 < response.size(); ++i)
            if (response[i])
                if (auto item = lexis::parse(*response[i])) // lines of unknown or unsupported types are skipped
                    data_.push_back(std::move(*item));

        const auto status = to_status(status_line_.type);
        const auto conn = connection_.lock();
        if (conn) {
            decode_mailboxes(*conn);
            conn->update_capability(status_line_);
            for (const auto& item : data_) conn->update_capability(item);
        }

        // The object that the command returns is produced from the answer of the server
        if (status == status::ok && object_to_return_ && conn)
            object_ = access::create_object(*object_to_return_, conn, path_, data_, status_line_);

        // The connection remembers what the server can do (LITERAL+ and others are taken into account then)
        if (object_ && object_->type() == object::t_capability && conn)
            conn->capability_ = std::static_pointer_cast<objects::capability>(object_);

        if (!process(status))
            return;

        // Unsolicited data (new messages, changed flags ...) belongs to the selected folder
        if (!data_consumed_ && conn)
            conn->untagged_update(data_);

        process_status(make_error(status_line_), status_message(status_line_));
    }

    boost::asio::any_io_executor request::executor_for(const std::weak_ptr<session>& conn) {
        if (const auto current = conn.lock()) return current->strand_;
        return boost::asio::system_executor{};
    }

    request::request(const std::weak_ptr<session>& conn, std::string args, callback_t callback,
        std::string name, const std::optional<object::object_t> object, process_lambda_t process_lambda, std::string path)
        : timed_object(executor_for(conn)),
        connection_(conn), name_(std::move(name)),
        args_(std::move(args)),
        path_(std::move(path)),
        callback_(std::move(callback)),
        object_to_return_(object),
        process_lambda_(std::move(process_lambda)) {
    }

    std::string request::message() const {
        std::string message = std::string(" ").append(name());
        if (!args_.empty())
            message.append(" ").append(args_);
        return message;
    }

    request_selected::request_selected(const std::shared_ptr<objects::folder>& folder, const std::string& args, callback_t callback,
        const std::string& name, const std::optional<object::object_t> object, process_lambda_t process_lambda)
        : request_authenticated(folder ? access::session_of(*folder) : nullptr, args, std::move(callback), name, object, std::move(process_lambda)) {
        if (folder) path_ = folder->path();
    }

    std::string request_selected::folder_name() {
        return path_;
    }

    // ======================================================================
    // Building of commands
    // ======================================================================
    std::optional<std::string> request::quote_name(const std::string& name, const callback_t& callback) {
        if (name.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos) {
            fail(callback, "The name contains a line break.");
            return std::nullopt;
        }
        return quote(name, callback);
    }

    std::optional<std::string> request::quote_mailbox(const std::shared_ptr<session>& session, const std::string& name, const callback_t& callback) {
        if (!session || session->utf8_names()) return quote_name(name, callback);
        if (name.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos) {     // before the encoding hides it
            fail(callback, "The name contains a line break.");
            return std::nullopt;
        }
        return quote(lexis::encode_mailbox(name), callback);
    }

    void request::decode_mailboxes(session& conn) {
        for (auto& item : data_) {
            if (item.type == lexis::response_type::enabled)
                if (const auto* words = item.get_if<std::vector<std::string>>(lexis::arg_t::words))
                    for (const auto& word : *words)
                        if (lexis::iequals(word, "UTF8=ACCEPT") || lexis::iequals(word, "IMAP4rev2"))
                            conn.utf8_enabled_ = true;
        }
        if (conn.utf8_names()) return;
        for (auto& item : data_) {
            for (std::size_t nth = 0;; ++nth) {
                const auto slot = item.slot(lexis::arg_t::mailbox, nth);
                if (!slot) break;
                if (auto* name = std::get_if<std::string>(&item.args[*slot])) *name = lexis::decode_mailbox(*name);
            }
            if (const auto slot = item.slot(lexis::arg_t::list_extended))
                if (auto* extension = std::get_if<lexis::list_extension>(&item.args[*slot]); extension && extension->old_name)
                    extension->old_name = lexis::decode_mailbox(*extension->old_name);
        }
    }

    std::optional<std::string> request::quote(const std::string& text, const callback_t& callback) {
        auto quoted = lexis::quote(text);
        if (!quoted) fail(callback, "The name contains characters that cannot be sent.");
        return quoted;
    }
}
