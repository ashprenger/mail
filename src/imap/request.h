// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 15.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_REQUEST_H
#define ASHPRENGER_MAIL_IMAP_REQUEST_H

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include <ashprenger/containers/timed.hpp>

#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/errors.h>
#include <ashprenger/mail/imap/object.h>
#include <ashprenger/mail/imap/acl_rights.h>
#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/search_criteria.h>
#include <ashprenger/mail/imap/core.h>
#include "keywords.h"
#include "lexis.h"

namespace ashprenger::mail::imap {
    class command;
    namespace objects { class folder; }
}

namespace ashprenger::mail::imap::detail {
    constexpr std::string_view const_str_noop = "NOOP";
    constexpr std::string_view const_str_capability = "CAPABILITY";
    constexpr std::string_view const_str_logout = "LOGOUT";
    constexpr std::string_view const_str_enable = "ENABLE";
    constexpr std::string_view const_str_id = "ID";
    constexpr std::string_view const_str_status = "STATUS";
    constexpr std::string_view const_str_namespace = "NAMESPACE";
    constexpr std::string_view const_str_search = "SEARCH";
    constexpr std::string_view const_str_uid_search = "UID SEARCH";
    constexpr std::string_view const_str_lsub = "LSUB";
    constexpr std::string_view const_str_getquota = "GETQUOTA";
    constexpr std::string_view const_str_getquotaroot = "GETQUOTAROOT";
    constexpr std::string_view const_str_setquota = "SETQUOTA";
    constexpr std::string_view const_str_getacl = "GETACL";
    constexpr std::string_view const_str_setacl = "SETACL";
    constexpr std::string_view const_str_deleteacl = "DELETEACL";
    constexpr std::string_view const_str_myrights = "MYRIGHTS";
    constexpr std::string_view const_str_getmetadata = "GETMETADATA";
    constexpr std::string_view const_str_setmetadata = "SETMETADATA";
    constexpr std::string_view const_str_authenticate = "AUTHENTICATE";
    constexpr std::string_view const_str_check = "CHECK";
    constexpr std::string_view const_str_expunge = "EXPUNGE";
    constexpr std::string_view const_str_store = "STORE";
    constexpr std::string_view const_str_copy = "COPY";
    constexpr std::string_view const_str_move = "MOVE";
    constexpr std::string_view const_str_fetch = "FETCH";
    constexpr std::string_view const_str_sort = "SORT";
    constexpr std::string_view const_str_thread = "THREAD";
    constexpr std::string_view const_str_login = "LOGIN";
    constexpr std::string_view const_str_select = "SELECT";
    constexpr std::string_view const_str_examine = "EXAMINE";
    constexpr std::string_view const_str_create = "CREATE";
    constexpr std::string_view const_str_delete = "DELETE";
    constexpr std::string_view const_str_rename = "RENAME";
    constexpr std::string_view const_str_subscribe = "SUBSCRIBE";
    constexpr std::string_view const_str_unsubscribe = "UNSUBSCRIBE";
    constexpr std::string_view const_str_list = "LIST";
    constexpr std::string_view const_str_starttls = "STARTTLS";
    constexpr std::string_view const_str_compress = "COMPRESS";
    constexpr std::string_view const_str_close = "CLOSE";
    constexpr std::string_view const_str_unselect = "UNSELECT";

    class request;
    class session;

    // Called when the answer of the server has arrived, before the callback. The command can change the state
    // of the connection here. Returns false to stop further processing (the callback is not called then).
    using process_lambda_t = std::function<bool(const std::shared_ptr<request>& self, status::status_t)>;


    // A command builds its text, sends it to the connection and processes the answer: the lines of the response
    // are parsed by the lexer, the object that the command returns is built from them.
    // One command on its way to the server and back: its text, the answer and the callback of the user.
    // The user gives commands through imap::command.
    class request : public timed_object {
        friend class session;
        friend class imap::command;
    public:
        // Fails the callback with the given error before the command goes to the server
        static void fail_with(const callback_t& callback, const errc code, const std::string& message) {
            invoke(callback, make_error_code(code), message, nullptr);
        }

        // Quoting of a folder name in the encoding of the session; public for the command helpers
        static std::optional<std::string> quote_folder(const std::shared_ptr<session>& session, const std::string& name, const callback_t& callback) {
            return quote_mailbox(session, name, callback);
        }
    protected:
        std::weak_ptr<session> connection_;
        std::string name_;
        std::string args_;                      // already quoted arguments, see lexis::quote
        std::string path_;                      // folder the command belongs to (SELECT, EXAMINE, CLOSE ...)

        callback_t callback_;

        std::optional<object::object_t> object_to_return_;
        std::shared_ptr<object> object_ {nullptr};

        // The answer of the server, parsed. Used by the command and by the hooks, the user does not see it.
        lexis::parsed status_line_ {};                  // tagged line: OK / NO / BAD [code] text
        std::vector<lexis::parsed> data_;               // recognized untagged lines in order of arrival
        bool data_consumed_ {false};                    // the data has been applied to a folder by the command itself

        process_lambda_t process_lambda_;

        void process_status(const error_code& ec, const std::string& message = {});

        virtual bool process(status::status_t status);

        void on_timeout() override;
        void on_clear() override;

        [[nodiscard]] std::string name() const;

        // Gets all lines of the response: the untagged ones followed by the tagged status line (without the tag).
        void process_response(const lexis::response_t& response);

        // Calls the callback of any kind with the result. The JSON callback gets the JSON of the object.
        static void invoke(const callback_t& callback, const error_code& ec, const std::string& message, const std::shared_ptr<object>& obj);
        static void fail(const callback_t& callback, const std::string& message);

        // The server has sent a continuation "+ ...". Returns true if the command has taken it (AUTHENTICATE).
        // The default is false: the continuation belongs to a synchronizing literal or to a refused AUTHENTICATE.
        virtual bool on_continuation(const std::shared_ptr<lexis::line_t>& line);
        // Sends one line of the dialogue that must not be shown by debug() (a response of AUTHENTICATE)
        void send_secret_line(const std::string& text);

        // Quoted form of a name. Calls the callback with an error and returns nothing if the name cannot be sent.
        static std::optional<std::string> quote(const std::string& text, const callback_t& callback);
        // The same for a name (folder, account, user, entry): a line break in a name is a mistake, it is refused here
        static std::optional<std::string> quote_name(const std::string& name, const callback_t& callback);
        // The same for the name of a folder (or a pattern of LIST): in modified UTF-7, if the session wants it
        static std::optional<std::string> quote_mailbox(const std::shared_ptr<session>& session, const std::string& name, const callback_t& callback);
        // The names of the folders in the answer, in UTF-8
        void decode_mailboxes(session& conn);

        template <typename T, typename... Args>
        static std::shared_ptr<T> create_command(Args&&... args) {
            // ReSharper disable once CppSmartPointerVsMakeFunction
            return std::shared_ptr<T>(new T(std::forward<Args>(args)...));
        }

        template <typename T, typename... Args>
        static void process_command(Args&&... args) {
            if (std::get<0>(std::forward_as_tuple(std::forward<Args>(args)...))) {
                const auto cmd_ptr = create_command<T>(std::forward<Args>(args)...);
                if (const auto conn = cmd_ptr->connection_.lock())
                    conn->process_command(cmd_ptr);
                else
                    cmd_ptr->process_status(make_error_code(errc::not_connected));
            } else {
                auto tuple = std::tuple<std::decay_t<Args>...>(std::forward<Args>(args)...);
                if constexpr ((std::is_same_v<callback_t, std::decay_t<Args>> || ...))
                    invoke(std::get<callback_t>(tuple), make_error_code(errc::invalid_argument), "First argument is nullptr.", nullptr);
            }
        }

        explicit request(const std::weak_ptr<session>& conn, std::string args, callback_t callback, std::string name,
            std::optional<object::object_t> object = std::nullopt, process_lambda_t process_lambda = nullptr,
            std::string path = {});

    private:
        // A safe executor even when the session has already gone (the command will fail with not_connected)
        static boost::asio::any_io_executor executor_for(const std::weak_ptr<session>& conn);

        // " NAME args": the connection puts the tag in front of it
        [[nodiscard]] std::string message() const;
    };

    // Commands are grouped by the state of the session they need

    class request_connected : public request {
    protected:
        using request::request;
    };

    class request_authenticated : public request {
    protected:
        using request::request;
    };

    class request_selected : public request_authenticated {
        friend class request;
    protected:
        explicit request_selected(const std::shared_ptr<objects::folder>& folder, const std::string& args, callback_t callback,
            const std::string& name, std::optional<object::object_t> object = std::nullopt, process_lambda_t process_lambda = nullptr);

    public:
        std::string folder_name();
    };

    class request_unselect : public request_selected {
    protected:
        using request_selected::request_selected;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_REQUEST_H
