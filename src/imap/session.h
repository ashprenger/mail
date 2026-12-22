// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 01.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_SESSION_H
#define ASHPRENGER_MAIL_IMAP_SESSION_H

#include <deque>
#include <string>
#include <boost/asio.hpp>
#include <ashprenger/streams.hpp>
#include <ashprenger/containers/timed.hpp>

#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/mail/imap/core.h>
#include "compress_stream.h"
#include "callback_list.h"
#include "lexis.h"
#include "request.h"
#include <ashprenger/mail/imap/object_capability.h>


namespace ashprenger::mail::imap::detail {
    namespace asio = boost::asio;
    using tcp = asio::ip::tcp;

    constexpr std::chrono::milliseconds default_command_timeout(10000);
    constexpr std::chrono::minutes default_noop_timeout(10);
    constexpr std::chrono::minutes default_idle_refresh(25);
    constexpr std::string_view const_str_idle = "IDLE";
    constexpr std::string_view const_str_done = "DONE";
    constexpr std::size_t max_line_size = 64 * 1024;
    constexpr std::size_t max_literal_size = 64 * 1024 * 1024;
    constexpr std::size_t max_bracket_depth = 32;

    class request;
    

    // The connection itself: the queue of the commands, the reading of the answers, the selected folder.
    // The user has it through imap::connection.
    class session : public std::enable_shared_from_this<session> {
        friend class request;
        friend struct access;
        friend class imap::command;

        asio::io_context& io_context_;
        asio::any_io_executor strand_;
        std::string host_;
        uint16_t port_;
        streams::proxy_options proxy_;
        std::shared_ptr<streams::tcp_stream> raw_stream_;
        std::shared_ptr<compressed_stream> stream_;
        security security_ {security::tls};
        bool upgrading_ {false};
        bool read_paused_ {false};
        std::shared_ptr<request> current_command_;
        std::shared_ptr<request> tls_request_;
        std::string tls_message_;

        bool bye_ {false};
        std::string bye_message_;

        bool auto_idle_ {true};
        bool idle_failed_ {false};
        bool idle_continuing_ {false};
        bool idle_stopping_ {false};
        bool idle_stop_requested_ {false};
        bool idle_start_pending_ {false};
        std::shared_ptr<request> idle_request_;
        std::optional<uint32_t> idle_token_;
        asio::steady_timer idle_refresh_timer_;

        std::atomic<bool> authenticated_ {false};

        char separator_ = '/';

        std::shared_ptr<objects::capability> capability_ { nullptr };

        asio::steady_timer noop_timer_;
        uint32_t token_id_ {0};

        std::mutex response_mutex_;
        lexis::response_t response_;
        std::chrono::steady_clock::duration command_timeout_ {default_command_timeout};
        std::shared_ptr<callback_list<disconnect_reason, const std::string&>> on_disconnected_;
        std::shared_ptr<callback_list<const std::string&>> on_bye_;
        std::shared_ptr<callback_list<const untagged_event&>> on_untagged_;
        std::shared_ptr<callback_list<>> on_reconnected_events_;
        timed_container<std::unordered_map<uint32_t, std::shared_ptr<request>>> awaiting_responses_;

        std::atomic<bool> processing_ {false};
        std::atomic<bool> folder_change_ {false};
        std::mutex queue_mutex_;
        std::queue<uint32_t> commands_queue_;

        // The parts of the command being sent that wait for the "+" of the server (synchronizing literals)
        std::mutex chunks_mutex_;
        std::deque<lexis::chunk> pending_chunks_;
        bool pending_secret_ {false};           // the command being sent has a password or a token

        std::atomic<bool> debug_ {false};
        std::atomic<bool> utf8_enabled_ {false};        // ENABLED UTF8=ACCEPT or IMAP4rev2

        // Reconnection: the command that has logged in (its name and its arguments, ready to be sent again) and
        // the folder that was selected when the connection was lost
        std::mutex login_mutex_;
        std::optional<std::pair<std::string, std::string>> login_;
        std::optional<auth_method> auth_method_;
        std::string auth_user_;
        std::string auth_secret_;
        std::string restore_folder_;                    // under folders_mutex_
        std::atomic<bool> closing_ {false};             // the user has disconnected or logged out: no auto reconnect
        std::atomic<bool> auto_reconnect_ {false};
        std::atomic<bool> reconnecting_ {false};
        std::atomic<uint64_t> generation_ {0};          // of the connection: the answers of an old one are ignored
        asio::steady_timer reconnect_timer_;
        status_lambda_t on_reconnected_;

        std::mutex folders_mutex_;
        std::string current_folder_ {};
        std::unordered_map<std::string, std::weak_ptr<objects::folder>> folders_;

        void start_noop_timer();

        void add_to_response(const std::shared_ptr<lexis::line_t>& line);
        // Keeps capability_ in sync with the greeting, * CAPABILITY and [CAPABILITY ...] in the status lines
        void update_capability(const lexis::parsed& item);
        void async_read(const std::shared_ptr<lexis::line_builder>& builder = nullptr);
        void async_read_literal(std::size_t size, const std::shared_ptr<lexis::line_builder>& builder);
        void read_literal(std::size_t size, const std::shared_ptr<lexis::line_builder>& builder) const;
        // A secret text (a password, a token) is not shown by debug()
        void async_write(const std::string& message, bool secret = false);
        void log(std::string_view direction, std::string_view text, bool secret = false) const;
        // Sends the pending parts of the command up to the next synchronizing literal. False if nothing is pending.
        bool send_pending_chunks();
        void clear_pending_chunks();

        void on_read(const std::shared_ptr<lexis::line_t>& line);

        // The connection has been broken or closed
        void connection_lost(uint64_t generation, disconnect_reason reason = disconnect_reason::network, const std::string& message = {});
        // Closes the connection; the state of the session is reset, the folders stay registered
        void close_connection();
        void schedule_reconnect(unsigned attempt);
        // After the login of a reconnection: the folder that was selected is selected again
        void restore_folder(const status_lambda_t& callback);
        std::shared_ptr<request_authenticated> make_select(const std::shared_ptr<objects::folder>& folder, const status_lambda_t& callback);
        // The command that has logged in successfully, for a reconnection
        void remember_login(const std::string& name, const std::string& args);
        void remember_authenticate(auth_method method, const std::string& user, const std::string& secret);

        // STARTTLS: the tagged OK of the command starts the handshake; after it the capabilities are asked again
        bool begin_tls_upgrade(const std::shared_ptr<request>& req);
        void upgrade_tls_step();
        void complete_starttls(const error_code& ec, const std::string& message);
        void starttls(const callback_t& callback);
        // AUTHENTICATE with SASL, see auth.cpp
        void begin_authenticate(auth_method method, const std::string& user, const std::string& secret, const callback_t& callback);
        void reconnect_after_connect(const status_lambda_t& callback);

        void command_timed_out(uint64_t generation);
        void fail_pending_with_timeout(const std::string& message);
        bool maybe_start_idle();
        void request_idle_stop();
        void on_idle_continuation();
        void on_idle_finished(const error_code& ec, const std::string& message);
        void protocol_failure(const std::string& message);
        void notify_disconnected(disconnect_reason reason, const std::string& message);
        void notify_bye(const std::string& message);
        void notify_untagged(const lexis::parsed& item);

        void write_command(uint32_t token_id, const std::shared_ptr<request>& cmd);
        void process_commands();
        void process_command(const std::shared_ptr<request>& cmd);
        void process_command_on_strand(const std::shared_ptr<request>& cmd);

        void folder_selected(const std::shared_ptr<objects::folder>& folder);
        void close_folder(const std::string& folder_name);
        void folder_unselected(const std::string& folder_name);
        void reset_current_folder();
        void folder_opened(const std::shared_ptr<request>& cmd, status::status_t result);
        void untagged_update(const std::vector<lexis::parsed>& data);
        std::shared_ptr<objects::folder> get_folder(const std::string& folder_name);
        bool is_current_folder(const std::string& folder_name);
        void change_folder(const std::shared_ptr<request_selected>& cmd, uint32_t token_id);
        void drop_command(const std::shared_ptr<request_selected>& cmd, uint32_t token_id, const error_code& ec, const std::string& message);

        void bye() {}
        void alert(const std::string&) {}

        session(asio::io_context& io_context, const std::string& host, std::optional<uint16_t> port, security security,
            bool verify_certificate, streams::proxy_options proxy);
    public:
        static std::shared_ptr<session> create(asio::io_context& io_context, const std::string& host,
            std::optional<uint16_t> port, security security = security::tls, bool verify_certificate = true,
            const ashprenger::mail::proxy_options& proxy = {});
        virtual ~session();

        void async_connect(const status_lambda_t& callback);
        void disconnect();
        // Connects again, logs in as before and selects the folder that was selected
        void reconnect(const status_lambda_t& callback);
        void auto_reconnect(bool on, const status_lambda_t& on_reconnected);

        bool connected() const;
        bool authenticated() const;
        bool tls_active() const;
        // The data of tls-server-end-point channel binding (empty without TLS)
        std::string channel_binding() const;
        // The names of the folders go in UTF-8 (UTF8=ACCEPT or IMAP4rev2 is in use), else in modified UTF-7
        bool utf8_names() const;

        std::shared_ptr<objects::capability> capability() const;

        char separator() const;
        void separator(char sep);

        // Overall time the user is ready to wait for one command (from queueing to the answer)
        void command_timeout(std::chrono::steady_clock::duration timeout);
        [[nodiscard]] std::chrono::steady_clock::duration command_timeout() const;

        void activate_folder(const std::shared_ptr<objects::folder>& folder, const callback_t& callback);
        void auto_idle(bool on);
        [[nodiscard]] bool auto_idle() const;

        void on_disconnected(disconnect_callback_t callback);
        void on_bye(bye_callback_t callback);
        void on_untagged(untagged_callback_t callback);
        [[nodiscard]] subscription subscribe_disconnected(disconnect_callback_t callback);
        [[nodiscard]] subscription subscribe_bye(bye_callback_t callback);
        [[nodiscard]] subscription subscribe_untagged(untagged_callback_t callback);
        [[nodiscard]] subscription subscribe_reconnected(std::function<void()> callback);

        // Prints the dialogue to the standard output (off by default). LOGIN and AUTHENTICATE are shown without
        // their arguments: the passwords and the tokens are hidden.
        void debug(bool on);
        bool enable_compression();
        [[nodiscard]] bool compressed() const;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_SESSION_H
