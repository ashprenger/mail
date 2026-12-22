// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 01.11.2026.
//


#include "keywords.h"
#include "session.h"
#include "proxy_convert.h"

#include <charconv>
#include "logger.h"
#include <utility>
#include <map>
#include <ranges>
#include <regex>

#include <ashprenger/mail/imap/core.h>
#include "lexis.h"
#include "request.h"
#include "auth.h"
#include "access.h"
#include "invoke.h"
#include <ashprenger/mail/imap/object_folder.h>

namespace ashprenger::mail::imap::detail {

    void session::start_noop_timer() {
        noop_timer_.cancel();
        if (!stream_->connected() || closing_ || upgrading_ || read_paused_) return;
        noop_timer_.expires_after(default_noop_timeout);
        noop_timer_.async_wait([this, self = shared_from_this()](const boost::system::error_code &ec) {
            if (ec || !stream_->connected() || closing_) return;
            if (idle_request_) return;
            if (upgrading_ || read_paused_) {
                start_noop_timer();
                return;
            }
            const auto cmd = request::create_command<request>(shared_from_this(), "", status_lambda_t(
                [this, self = shared_from_this()](const error_code& noop_ec, const std::string&) {
                    if (noop_ec == boost::asio::error::operation_aborted || closing_) return;
                    if (noop_ec) {
                        connection_lost(generation_.load(), disconnect_reason::timeout, "The keepalive NOOP has timed out.");
                        return;
                    }
                    start_noop_timer();
                }), std::string(const_str_noop));
            process_command(cmd);
        });
    }

    void session::add_to_response(const std::shared_ptr<lexis::line_t> &line) {
        std::lock_guard<std::mutex> lock(response_mutex_);
        response_.emplace_back(line);
    }

    // Reads one line. A line that ends with a literal announcement "{N}" is continued after the literal
    // payload, so the builder is carried over until the whole line has been read.
    void session::async_read(const std::shared_ptr<lexis::line_builder>& builder) {
        auto line_builder = builder ? builder : std::make_shared<lexis::line_builder>();
        stream_->async_read_until("\r\n",
            [this, self = shared_from_this(), line_builder, generation = generation_.load()](const boost::system::error_code& ec, std::size_t bytes_read) {
                if (generation != generation_) return;      // the read of a connection that has been replaced
                if (ec) {
                    if (ec == boost::asio::error::message_size) {
                        protocol_failure("The line from the server is too long.");
                        return;
                    }
                    connection_lost(generation, disconnect_reason::network, ec.message());
                    return;
                }
                if (bytes_read > max_line_size + 2) {
                    protocol_failure("The line from the server is too long.");
                    return;
                }
                std::string line = stream_->take(bytes_read);
                line.resize(line.size() - 2);       // without CRLF
                log("S:", line);
                if (const auto lit_size = lexis::literal_size(line)) {
                    if (*lit_size > max_literal_size) {
                        protocol_failure("The literal from the server is too large.");
                        return;
                    }
                    line_builder->feed(std::string_view(line).substr(0, line.rfind('{')));
                    if (line_builder->overflow()) {
                        protocol_failure("The response has too many nested groups.");
                        return;
                    }
                    async_read_literal(*lit_size, line_builder);
                } else {
                    line_builder->feed(line);
                    if (line_builder->overflow()) {
                        protocol_failure("The response has too many nested groups.");
                        return;
                    }
                    on_read(line_builder->finish());
                    if (!upgrading_ && !read_paused_) async_read();
                }
        });
    }

    void session::async_read_literal(const std::size_t size, const std::shared_ptr<lexis::line_builder>& builder) {
        if (stream_->available() < size) {
            stream_->async_read_exactly(size,
        [this, self = shared_from_this(), size, builder, generation = generation_.load()](const boost::system::error_code& ec, std::size_t) {
                if (generation != generation_) return;
                if (ec) {
                    if (ec == boost::asio::error::message_size) {
                        protocol_failure("The literal from the server is too large.");
                        return;
                    }
                    connection_lost(generation, disconnect_reason::network, ec.message());
                    return;
                }
                read_literal(size, builder);
                async_read(builder);
            });
        } else {
            read_literal(size, builder);
            async_read(builder);
        }
    }

    void session::read_literal(const std::size_t size, const std::shared_ptr<lexis::line_builder>& builder) const {
        builder->literal(stream_->take(size));
    }

    void session::log(const std::string_view direction, const std::string_view text, const bool secret) const {
        if (!debug_) return;
        // Of a secret command only the tag and the name are shown: "A00001 LOGIN <hidden>"
        internal::log_dialogue("imap", direction, text, secret, 2);
    }

    void session::async_write(const std::string &message, const bool secret) {
        log("C:", message, secret);
        // The stream keeps the text alive until the end of the write
        const auto message_in_heap = std::make_shared<std::string>(message + "\r\n");
        stream_->async_write(message_in_heap, [this, self = shared_from_this(), generation = generation_.load()](const boost::system::error_code& ec, std::size_t) {
            if (ec && generation == generation_)
                connection_lost(generation, disconnect_reason::network, ec.message());
        });
    }

    void session::update_capability(const lexis::parsed& item) {
        using rt = lexis::response_type;
        if (item.type == rt::capability) {
            if (const auto* words = item.get_if<std::vector<std::string>>(lexis::arg_t::words); words && !words->empty()) {
                capability_ = access::make_capability_words(*words);
            }
            return;
        }
        if (item.type == rt::ok || item.type == rt::preauth || item.type == rt::bad || item.type == rt::no) {
            if (const auto* code = item.get_if<lexis::text_code>(lexis::arg_t::resp_text_code);
                code && code->name == "CAPABILITY" && !code->args.empty())
                capability_ = access::make_capability_words(code->args);
        }
    }

    void session::on_read(const std::shared_ptr<lexis::line_t>& line) {
        if (line->empty() || line->front().type != lexis::node::t_atom) return;

        // The first word is "+" (continuation), "*" (untagged response) or the tag of a command
        const std::string first = line->front().text;
        line->erase(line->begin());

        if (first == "+") {
            if (idle_request_ && current_command_ == idle_request_) {
                on_idle_continuation();
                return;
            }
            if (processing_) {
                if (current_command_ && current_command_->on_continuation(line)) return;
                if (!send_pending_chunks()) {
                    // The server has refused an AUTHENTICATE and tells why: the empty line makes it finish with NO
                    async_write("");
                }
            }
            return;
        }

        if (first == "*") {
            const auto parsed = lexis::parse(line);
            if (parsed) update_capability(*parsed);
            if (!line->empty() && line->front().type == lexis::node::t_atom && lexis::iequals(line->front().text, const_str_bye)) {
                bye_ = true;
                bye_message_.clear();
                if (parsed && parsed->type == lexis::response_type::bye)
                    if (const auto* text = parsed->get_if<std::string>(lexis::arg_t::text)) bye_message_ = *text;
                notify_bye(bye_message_);
                add_to_response(line);
            } else if (idle_request_ && current_command_ == idle_request_) {
                if (parsed) untagged_update({*parsed});
            } else if (!processing_) {
                // Nobody waits for it: a message has arrived or has been removed, the selected folder must know that
                if (parsed) untagged_update({*parsed});
            } else
                add_to_response(line);
            if (parsed) notify_untagged(*parsed);
            return;
        }

        // Tagged response "A00001 OK ...": the last line of the response of that command
        uint32_t command_id = 0;
        if (first.size() < 2 || first[0] != 'A') return;
        if (const auto [ptr, ec] = std::from_chars(first.data() + 1, first.data() + first.size(), command_id);
            ec != std::errc{} || ptr != first.data() + first.size()) return;

        add_to_response(line);
        clear_pending_chunks();     // a command that is refused before its literal is sent ends here

        lexis::response_t response;
        {
            std::lock_guard<std::mutex> lock(response_mutex_);
            response = std::move(response_);
            response_.clear();
        }

        const bool pausing_response = current_command_ && (current_command_->name_ == const_str_starttls
            || current_command_->name_ == const_str_compress);
        if (pausing_response) read_paused_ = true;     // no read while STARTTLS/COMPRESS is being processed
        current_command_.reset();
        awaiting_responses_.with_lock([this, command_id, response = std::move(response)](auto& map) {
            if (map.contains(command_id)) {
                const auto cmd = map.at(command_id);
                cmd->stop_timer();
                map.erase(command_id);
                cmd->process_response(response);
            }

            if (upgrading_) return;     // STARTTLS: the queue waits for the handshake and the new CAPABILITY
            if (read_paused_) {
                read_paused_ = false;
                async_read();
            }
            processing_ = false;
            process_commands();
        });

    }

    void session::write_command(uint32_t token_id, const std::shared_ptr<request> &cmd) {
        processing_ = true;
        current_command_ = cmd;
        if (cmd->name_ == const_str_logout) closing_ = true;     // the server closes the connection after it

        auto mode = lexis::literal_mode::sync;
        if (capability_ && capability_->has("LITERAL+")) mode = lexis::literal_mode::plus;
        else if (capability_ && capability_->has("LITERAL-")) mode = lexis::literal_mode::minus;

        auto chunks = lexis::split_literals(std::format("A{:08}", token_id).append(cmd->message()), mode);
        {
            std::lock_guard<std::mutex> lock(chunks_mutex_);
            pending_chunks_.assign(std::make_move_iterator(chunks.begin()), std::make_move_iterator(chunks.end()));
            pending_secret_ = cmd->name_ == const_str_login || cmd->name_ == const_str_authenticate;
        }
        send_pending_chunks();
    }

    // The parts that need no "+" are joined and written at once: the stream must not have two writes at a time
    bool session::send_pending_chunks() {
        std::string text;
        bool secret;
        {
            std::lock_guard<std::mutex> lock(chunks_mutex_);
            if (pending_chunks_.empty()) return false;
            secret = pending_secret_;
            while (!pending_chunks_.empty()) {
                auto part = std::move(pending_chunks_.front());
                pending_chunks_.pop_front();
                if (!text.empty()) text.append("\r\n");
                text.append(part.text);
                if (part.wait) break;
            }
        }
        async_write(text, secret);
        return true;
    }

    void session::clear_pending_chunks() {
        std::lock_guard<std::mutex> lock(chunks_mutex_);
        pending_chunks_.clear();
    }

    // Sends the next command of the queue. A command for a folder (request_selected) needs that folder to be
    // selected on the server: if another one is selected, the folder is switched automatically first.
    void session::process_commands() {
        awaiting_responses_.with_lock([this, self = shared_from_this()] (auto& map) {
            {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            while (!processing_ && !folder_change_ && !commands_queue_.empty()) {
                const auto token_id = commands_queue_.front();

                const auto it = map.find(token_id);
                if (it == map.end()) {
                    commands_queue_.pop();
                    continue;
                }

                const auto cmd = it->second;

                // A password or a token must not go in the open on a security::starttls connection
                if ((cmd->name_ == const_str_login || cmd->name_ == const_str_authenticate)
                    && security_ == security::starttls && !stream_->tls_active()) {
                    commands_queue_.pop();
                    cmd->stop_timer();
                    map.erase(it);
                    boost::asio::post(strand_, [cmd, self]() {
                        cmd->process_status(make_error_code(errc::encryption_required),
                            "The connection is not encrypted: call starttls() first.");
                    });
                    continue;
                }

                if (const auto selected = std::dynamic_pointer_cast<request_selected>(cmd);
                    selected && !is_current_folder(selected->path_)) {
                    if (std::dynamic_pointer_cast<request_unselect>(selected)) {
                        // The folder is not selected, there is nothing to unselect. The command must not be
                        // sent: it would unselect the folder that is selected at the moment.
                        commands_queue_.pop();
                        cmd->stop_timer();
                        map.erase(it);
                        boost::asio::post(strand_, [cmd, self]() {
                            cmd->process_status({}, "Returned to the authenticated state.");
                        });
                    } else
                        change_folder(selected, token_id);
                    continue;
                }

                write_command(token_id, cmd);
                commands_queue_.pop();
                break;
            }
            }
            bool queue_empty = false;
            {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                queue_empty = commands_queue_.empty();
            }
            if (!processing_ && !folder_change_ && queue_empty)
                maybe_start_idle();
        });
    }

    void session::process_command(const std::shared_ptr<request>& cmd) {
        boost::asio::dispatch(strand_, [self = shared_from_this(), cmd]() {
            self->process_command_on_strand(cmd);
        });
    }

    void session::process_command_on_strand(const std::shared_ptr<request>& cmd) {
        if (!stream_->connected()) {
            cmd->process_status(make_error_code(errc::not_connected));
            return;
        }
        if (const auto c_conn = std::dynamic_pointer_cast<request_connected>(cmd); c_conn && authenticated_) {
            cmd->process_status(make_error_code(errc::already_logged_in));
            return;
        }
        if (const auto auth = std::dynamic_pointer_cast<request_authenticated>(cmd); auth && !authenticated_) {
            cmd->process_status(make_error_code(errc::not_logged_in));
            return;
        }
        if (const auto selected = std::dynamic_pointer_cast<request_selected>(cmd); selected && !get_folder(selected->folder_name())) {
            cmd->process_status(make_error_code(errc::folder_closed));
            return;
        }

        uint32_t token_id;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            token_id = ++token_id_;
        }

        // The command is added to the table of the awaiting ones and to the queue by the same strand, one after
        // another: process_commands must never see a token that is not in the table yet, it would drop the command
        awaiting_responses_.emplace(token_id, cmd, command_timeout_);
        awaiting_responses_.with_lock([this, token_id](auto&) {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            commands_queue_.emplace(token_id);
        });

        request_idle_stop();
        process_commands();
    }

    void session::folder_selected(const std::shared_ptr<objects::folder> &folder) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        if (!folders_.contains(folder->path()))
            folders_.emplace(folder->path(), folder);
        current_folder_ = folder->path();

        for (auto folder_record = folders_.begin(); folder_record != folders_.end();)
            if (folder_record->second.lock())
                ++folder_record;
            else
                folder_record = folders_.erase(folder_record);
    }

    void session::close_folder(const std::string &folder_name) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        if (const auto it = folders_.find(folder_name); it != folders_.end()) {
            if (const auto folder = it->second.lock())
                access::invalidate(*folder);
            folders_.erase(it);
        }
        if (current_folder_ == folder_name)
            current_folder_ = "";
    }

    // The folder is no longer selected on the server, but it stays registered and valid:
    // the next command for it selects it again automatically.
    // The answer to SELECT or EXAMINE has arrived: the folder becomes the selected one, or nothing is selected
    void session::folder_opened(const std::shared_ptr<request>& cmd, const status::status_t result) {
        if (result != status::ok) {
            reset_current_folder();     // a failed SELECT or EXAMINE leaves the session without a selected folder
            return;
        }
        if (!cmd->object_ || cmd->object_->type() != object::t_folder) return;

        auto folder = std::static_pointer_cast<objects::folder>(cmd->object_);
        if (const auto known = get_folder(cmd->path_)) {
            // The folder was selected before: keep its object, so everybody sees the same state
            access::update_folder(*known, cmd->data_, &cmd->status_line_);
            folder = known;
            cmd->object_ = known;
        }
        folder_selected(folder);
        cmd->data_consumed_ = true;     // the folder has got the data when it was created or updated
    }

    // A failed SELECT or EXAMINE leaves the session without a selected folder (RFC 9051, 6.3.2)
    void session::reset_current_folder() {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        current_folder_.clear();
    }
    void session::folder_unselected(const std::string &folder_name) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        if (current_folder_ == folder_name)
            current_folder_ = "";
    }

    void session::untagged_update(const std::vector<lexis::parsed> &data) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        if (!current_folder_.empty() && folders_.contains(current_folder_))
            if (const auto folder = folders_.at(current_folder_).lock())
                access::update_folder(*folder, data);
    }

    std::shared_ptr<objects::folder> session::get_folder(const std::string &folder_name) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        if (folders_.contains(folder_name)) {
            if (const auto folder = folders_.at(folder_name).lock())
                return folder;
            folders_.erase(folder_name);
        }
        return nullptr;
    }

    bool session::is_current_folder(const std::string &folder_name) {
        std::lock_guard<std::mutex> lock(folders_mutex_);
        return current_folder_ == folder_name;
    }

    // Selects (or examines, if the folder was opened read-only) the folder the command belongs to. Called from
    // process_commands with the queue locked. The command stays at the head of the queue until the folder is
    // selected, then process_commands sends it.
    void session::change_folder(const std::shared_ptr<request_selected>& cmd, const uint32_t token_id) {
        const auto folder = get_folder(cmd->path_);
        if (!folder) {
            drop_command(cmd, token_id, make_error_code(errc::folder_closed), {});
            return;
        }

        folder_change_ = true;
        const auto cmd_select = make_select(folder, [this, cmd, token_id, self = shared_from_this()](const error_code& ec, const std::string& message) {
            if (ec) {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                drop_command(cmd, token_id, ec, message);
            }
            folder_change_ = false;
            process_commands();
        });

        awaiting_responses_.emplace(++token_id_, cmd_select, command_timeout_);
        write_command(token_id_, cmd_select);
    }

    // SELECT, or EXAMINE for a folder that was opened read-only, of a known folder: its object is updated
    std::shared_ptr<request_authenticated> session::make_select(const std::shared_ptr<objects::folder>& folder, const status_lambda_t& callback) {
        return request::create_command<request_authenticated>(shared_from_this(),
            lexis::quote(utf8_names() ? folder->path() : lexis::encode_mailbox(folder->path())).value_or(folder->path()), callback,
            std::string(folder->read_only() ? const_str_examine : const_str_select), std::nullopt,
            [this, folder, self = shared_from_this()](const std::shared_ptr<request>& select, const status::status_t status) {
                if (status == status::ok) {
                    {
                        std::lock_guard<std::mutex> lock(folders_mutex_);
                        current_folder_ = folder->path();
                    }
                    access::update_folder(*folder, select->data_, &select->status_line_);  // the state of the folder, READ-ONLY/READ-WRITE and so on
                    select->data_consumed_ = true;              // it must not be applied once more as an untagged update
                } else
                    reset_current_folder();
                return true;
            });
    }

    // Removes the command that cannot be sent from the queue and reports the error. The queue must be locked.
    void session::drop_command(const std::shared_ptr<request_selected> &cmd, const uint32_t token_id, const error_code& ec, const std::string& message) {
        if (!commands_queue_.empty() && commands_queue_.front() == token_id)
            commands_queue_.pop();

        awaiting_responses_.with_lock([cmd, token_id](auto& map) {
            cmd->stop_timer();
            map.erase(token_id);
        });

        // The callback of the user may send commands: it must not be called with the queue locked
        boost::asio::post(strand_, [cmd, ec, message, self = shared_from_this()]() { cmd->process_status(ec, message); });
    }

    session::session(asio::io_context &io_context, const std::string& host, const std::optional<uint16_t> port,
        const security security, const bool verify_certificate, streams::proxy_options proxy)
        : io_context_(io_context),
        strand_(asio::make_strand(io_context.get_executor())),
        host_(host),
        port_(port ? *port : (security == security::tls ? 993 : 143)),
        proxy_(std::move(proxy)),
        security_(security),
        idle_refresh_timer_(strand_),
        noop_timer_(strand_),
        on_disconnected_(std::make_shared<callback_list<disconnect_reason, const std::string&>>()),
        on_bye_(std::make_shared<callback_list<const std::string&>>()),
        on_untagged_(std::make_shared<callback_list<const untagged_event&>>()),
        on_reconnected_events_(std::make_shared<callback_list<>>()),
        awaiting_responses_(strand_),
        reconnect_timer_(strand_) {

        streams::tls_options options;
        options.verify = verify_certificate;
        const auto mode = security == security::tls ? streams::tls_mode::implicit_tls
            : security == security::starttls ? streams::tls_mode::starttls : streams::tls_mode::plain;
        raw_stream_ = streams::tcp_stream::create(strand_, host_, port_, mode, std::move(options));
        raw_stream_->set_max_line(max_line_size);
        raw_stream_->set_max_buffer_size(max_literal_size + max_line_size + 1024);
        stream_ = std::make_shared<compressed_stream>(raw_stream_);
        stream_->set_max_line(max_line_size);
        stream_->set_max_buffer_size(max_literal_size + max_line_size + 1024);
        if (!verify_certificate && security != security::none)
            internal::log(log_level::warning, "imap", "The certificate of " + host + " is not checked.");
    }

    std::shared_ptr<session> session::create(asio::io_context &io_context, const std::string &host,
        std::optional<uint16_t> port, const security security, bool verify_certificate,
        const ashprenger::mail::proxy_options& proxy) {
        return std::shared_ptr<session>(new session(io_context, host, port, security, verify_certificate, internal::to_stream_proxy(proxy)));
    }

    session::~session() {
        closing_ = true;
        reconnect_timer_.cancel();
        close_connection();
    }

    void session::async_connect(const status_lambda_t& callback) {
        if (stream_->connected()) {
            boost::asio::post(strand_, [callback]() {
                if (callback) callback({}, "Already connected.");
            });
            return;
        }

        auto lambda = callback;
        closing_ = false;
        idle_failed_ = false;
        streams::async_connect_proxy(raw_stream_, host_, port_, proxy_,
            [this, self = shared_from_this(), lambda](const boost::system::error_code &ec, const tcp::endpoint&) {
            ++generation_;          // the reads and writes of the connection before are ignored from now on
            if (ec) {
                lambda(ec, ec.message());   // the error of the network is passed as it is
                return;
            }
            async_read();
            start_noop_timer();
            lambda({}, {});
        });
    }

    void session::disconnect() {
        const bool was_connected = stream_->connected();
        closing_ = true;
        reconnect_timer_.cancel();
        close_connection();
        if (was_connected) notify_disconnected(disconnect_reason::closed, "Disconnected by the user.");
    }

    void session::close_connection() {
        upgrading_ = false;
        read_paused_ = false;
        idle_refresh_timer_.cancel();
        idle_request_.reset();
        idle_token_.reset();
        idle_continuing_ = false;
        idle_stopping_ = false;
        idle_stop_requested_ = false;
        idle_start_pending_ = false;
        current_command_.reset();
        if (auto req = std::exchange(tls_request_, nullptr))
            req->process_status(boost::asio::error::operation_aborted, "The connection has been closed.");
        awaiting_responses_.clear();
        noop_timer_.cancel();
        {
            std::lock_guard<std::mutex> lock(response_mutex_);
            response_.clear();
        }
        authenticated_ = false;
        utf8_enabled_ = false;
        capability_ = nullptr;
        bye_ = false;
        bye_message_.clear();
        stream_->disconnect();

        // Nothing is selected and nothing is sent any more. The folders stay registered: after a reconnect
        // they are selected again automatically.
        processing_ = false;
        folder_change_ = false;
        clear_pending_chunks();
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            commands_queue_ = std::queue<uint32_t>();
        }
        {
            std::lock_guard<std::mutex> lock(folders_mutex_);
            if (!current_folder_.empty()) restore_folder_ = current_folder_;
            current_folder_.clear();
        }
    }

    void session::connection_lost(const uint64_t generation, disconnect_reason reason, const std::string& message) {
        if (generation != generation_) return;
        ++generation_;              // the other read or write of this connection must not come here again
        std::string text = message;
        if (reason == disconnect_reason::network && bye_) {
            reason = disconnect_reason::bye;
            if (!bye_message_.empty()) text = bye_message_;
        }
        if (reason == disconnect_reason::timeout) fail_pending_with_timeout(text.empty() ? "The command has timed out." : text);
        close_connection();
        notify_disconnected(reason, text);
        if (closing_ || !auto_reconnect_ || reconnecting_) return;
        internal::log(log_level::warning, "imap", "The connection is lost, reconnecting.");
        schedule_reconnect(0);
    }

    void session::command_timed_out(const uint64_t generation) {
        if (generation != generation_ || closing_ || !stream_->connected()) return;
        const std::string message = "The command has timed out.";
        fail_pending_with_timeout(message);
        connection_lost(generation, disconnect_reason::timeout, message);
    }

    void session::fail_pending_with_timeout(const std::string& message) {
        std::vector<std::shared_ptr<request>> pending;
        awaiting_responses_.with_lock([&pending](auto& map) {
            pending.reserve(map.size());
            for (const auto& [id, cmd] : map) pending.push_back(cmd);
        });
        for (const auto& cmd : pending)
            cmd->process_status(make_error_code(errc::timeout), message);
    }

    void session::command_timeout(const std::chrono::steady_clock::duration timeout) {
        if (timeout > std::chrono::steady_clock::duration::zero()) command_timeout_ = timeout;
    }

    std::chrono::steady_clock::duration session::command_timeout() const {
        return command_timeout_;
    }

    bool session::maybe_start_idle() {
        if (!auto_idle_ || idle_failed_ || idle_request_ || idle_start_pending_ || !stream_ || !stream_->connected() || closing_)
            return false;
        if (processing_ || folder_change_ || upgrading_ || read_paused_ || !authenticated_)
            return false;
        const auto caps = capability_;
        if (!caps || !(caps->has("IDLE") || caps->standard() == "IMAP4rev2"))
            return false;
        {
            std::lock_guard<std::mutex> lock(folders_mutex_);
            if (current_folder_.empty()) return false;
        }
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (!commands_queue_.empty()) return false;
        }
        uint32_t token = 0;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            token = ++token_id_;
        }
        const auto req = request::create_command<request>(shared_from_this(), "", status_lambda_t(
            [this, self = shared_from_this()](const error_code& ec, const std::string& message) {
                on_idle_finished(ec, message);
            }), std::string(const_str_idle));
        idle_start_pending_ = true;
        awaiting_responses_.emplace(token, req, std::optional<std::chrono::steady_clock::duration>{});
        awaiting_responses_.with_lock([this, self = shared_from_this(), token, req](auto& map) {
            idle_start_pending_ = false;
            if (!map.contains(token)) return;
            bool queue_empty = false;
            {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                queue_empty = commands_queue_.empty();
            }
            if (!auto_idle_ || idle_failed_ || idle_request_ || idle_stop_requested_ || processing_ || folder_change_
                || upgrading_ || read_paused_ || closing_ || !stream_->connected() || !queue_empty) {
                idle_stop_requested_ = false;
                map.erase(token);
                return;
            }
            idle_request_ = req;
            idle_token_ = token;
            idle_continuing_ = false;
            idle_stopping_ = false;
            idle_stop_requested_ = false;
            noop_timer_.cancel();
            write_command(token, req);
        });
        return true;
    }

    void session::request_idle_stop() {
        if (idle_stopping_) return;
        idle_stop_requested_ = true;
        if (!idle_request_) return;
        if (!idle_continuing_) return;
        idle_stopping_ = true;
        idle_stop_requested_ = false;
        idle_refresh_timer_.cancel();
        async_write(std::string(const_str_done));
    }

    void session::on_idle_continuation() {
        idle_continuing_ = true;
        bool queue_empty = false;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            queue_empty = commands_queue_.empty();
        }
        if (idle_stop_requested_ || !queue_empty) {
            request_idle_stop();
            return;
        }
        idle_refresh_timer_.cancel();
        idle_refresh_timer_.expires_after(default_idle_refresh);
        idle_refresh_timer_.async_wait([this, self = shared_from_this()](const error_code& ec) {
            if (ec || !idle_request_ || !idle_continuing_) return;
            request_idle_stop();
        });
    }

    void session::on_idle_finished(const error_code& ec, const std::string&) {
        idle_refresh_timer_.cancel();
        const bool aborted = ec == boost::asio::error::operation_aborted;
        if (idle_request_) {
            idle_request_.reset();
            idle_token_.reset();
            if (!aborted && !closing_ && stream_ && stream_->connected()) {
                if (ec) idle_failed_ = true;
                start_noop_timer();
            }
        }
        idle_continuing_ = false;
        idle_stopping_ = false;
        idle_stop_requested_ = false;
    }

    void session::activate_folder(const std::shared_ptr<objects::folder>& folder, const callback_t& callback) {
        boost::asio::dispatch(strand_, [this, self = shared_from_this(), folder, callback]() {
            if (!folder || folder->invalid()) {
                internal::invoke<object>(callback, make_error_code(errc::folder_closed), "The folder has been closed.", nullptr);
                return;
            }
            if (!stream_ || !stream_->connected()) {
                internal::invoke<object>(callback, make_error_code(errc::not_connected), "There is no connection to the server.", nullptr);
                return;
            }
            if (!authenticated_) {
                internal::invoke<object>(callback, make_error_code(errc::not_logged_in), "The command requires authentication.", nullptr);
                return;
            }
            if (is_current_folder(folder->path())) {
                internal::invoke<object>(callback, {}, "The folder is already selected.", nullptr);
                maybe_start_idle();
                return;
            }
            const auto cmd = make_select(folder, status_lambda_t(
                [callback](const error_code& ec, const std::string& message) {
                    internal::invoke<object>(callback, ec, message, nullptr);
                }));
            process_command_on_strand(cmd);
        });
    }

    void session::auto_idle(const bool on) {
        boost::asio::dispatch(strand_, [this, self = shared_from_this(), on]() {
            auto_idle_ = on;
            if (!on) {
                request_idle_stop();
                return;
            }
            if (!maybe_start_idle()) start_noop_timer();
        });
    }

    bool session::auto_idle() const {
        return auto_idle_;
    }

    void session::protocol_failure(const std::string& message) {
        const auto generation = generation_.load();
        if (current_command_) {
            const auto cmd = current_command_;
            cmd->process_status(make_error_code(errc::protocol_error), message);
        }
        if (generation == generation_.load())
            connection_lost(generation, disconnect_reason::network, message);
    }

    void session::notify_disconnected(const disconnect_reason reason, const std::string& message) {
        if (on_disconnected_) on_disconnected_->notify(reason, message);
    }

    void session::notify_bye(const std::string& message) {
        if (on_bye_) on_bye_->notify(message);
    }

    void session::on_disconnected(disconnect_callback_t callback) {
        if (!on_disconnected_) return;
        if (!callback) on_disconnected_->clear();
        else on_disconnected_->add_permanent(std::move(callback));
    }

    void session::on_bye(bye_callback_t callback) {
        if (!on_bye_) return;
        if (!callback) on_bye_->clear();
        else on_bye_->add_permanent(std::move(callback));
    }

    subscription session::subscribe_disconnected(disconnect_callback_t callback) {
        return on_disconnected_ ? on_disconnected_->add(std::move(callback)) : subscription{};
    }

    subscription session::subscribe_bye(bye_callback_t callback) {
        return on_bye_ ? on_bye_->add(std::move(callback)) : subscription{};
    }

    void session::on_untagged(untagged_callback_t callback) {
        if (!on_untagged_) return;
        if (!callback) on_untagged_->clear();
        else on_untagged_->add_permanent(std::move(callback));
    }

    subscription session::subscribe_untagged(untagged_callback_t callback) {
        return on_untagged_ ? on_untagged_->add(std::move(callback)) : subscription{};
    }

    subscription session::subscribe_reconnected(std::function<void()> callback) {
        return on_reconnected_events_ ? on_reconnected_events_->add(std::move(callback)) : subscription{};
    }

    void session::notify_untagged(const lexis::parsed& item) {
        if (!on_untagged_) return;
        using rt = lexis::response_type;
        using arg = lexis::arg_t;
        untagged_event event;
        switch (item.type) {
            case rt::status:
                event.type = untagged_event::kind::status;
                if (const auto* name = item.get_if<std::string>(arg::mailbox)) {
                    event.mailbox = *name;
                    if (!utf8_names()) event.mailbox = lexis::decode_mailbox(event.mailbox);
                }
                event.object = access::create_object(item);
                break;
            case rt::fetch:
                event.type = untagged_event::kind::fetch;
                if (const auto* number = item.get_if<uint64_t>(arg::nz_number)) event.number = static_cast<uint32_t>(*number);
                {
                    std::lock_guard<std::mutex> lock(folders_mutex_);
                    event.mailbox = current_folder_;
                }
                event.object = access::create_object(item);
                break;
            case rt::exists:
                event.type = untagged_event::kind::exists;
                if (const auto* number = item.get_if<uint64_t>(arg::number)) event.number = static_cast<uint32_t>(*number);
                {
                    std::lock_guard<std::mutex> lock(folders_mutex_);
                    event.mailbox = current_folder_;
                }
                break;
            case rt::expunge:
                event.type = untagged_event::kind::expunge;
                if (const auto* number = item.get_if<uint64_t>(arg::nz_number)) event.number = static_cast<uint32_t>(*number);
                {
                    std::lock_guard<std::mutex> lock(folders_mutex_);
                    event.mailbox = current_folder_;
                }
                break;
            case rt::list:
            case rt::lsub:
                event.type = untagged_event::kind::list;
                if (const auto* name = item.get_if<std::string>(arg::mailbox)) {
                    event.mailbox = *name;
                    if (!utf8_names()) event.mailbox = lexis::decode_mailbox(event.mailbox);
                }
                event.object = access::create_object(item);
                break;
            case rt::vanished:
                event.type = untagged_event::kind::vanished;
                {
                    std::lock_guard<std::mutex> lock(folders_mutex_);
                    event.mailbox = current_folder_;
                }
                break;
            case rt::bye:
                event.type = untagged_event::kind::bye;
                event.mailbox = bye_message_;
                break;
            default:
                event.type = untagged_event::kind::other;
                break;
        }
        if (processing_ && current_command_ && !(idle_request_ && current_command_ == idle_request_)) {
            const auto& name = current_command_->name_;
            if (item.type == rt::fetch && (name == "FETCH" || name == "UID FETCH")) event.solicited = true;
            else if ((item.type == rt::list || item.type == rt::lsub) && (name == "LIST" || name == "LSUB")) event.solicited = true;
        }
        on_untagged_->notify(event);
    }

    // The attempts are made after 1, 2, 4, 8, 16 and 30 seconds; the error of the last one is told to the user
    void session::schedule_reconnect(const unsigned attempt) {
        constexpr unsigned max_attempts = 6;
        reconnecting_ = true;
        reconnect_timer_.expires_after(std::chrono::seconds(std::min(1u << attempt, 30u)));
        reconnect_timer_.async_wait([this, self = shared_from_this(), attempt](const boost::system::error_code& ec) {
            if (ec || closing_) {
                reconnecting_ = false;
                return;
            }
            reconnect([this, self, attempt](const error_code& result, const std::string& message) {
                if (result && !stream_->connected() && !closing_ && attempt + 1 < max_attempts)
                    return schedule_reconnect(attempt + 1);
                reconnecting_ = false;
                if (result) internal::log(log_level::error, "imap", "The reconnection has failed: " + result.message());
                if (on_reconnected_) on_reconnected_(result, message);
            });
        });
    }

    void session::reconnect(const status_lambda_t& callback) {
        const auto done = [callback](const error_code& ec, const std::string& message) { if (callback) callback(ec, message); };
        ++generation_;
        close_connection();
        async_connect([this, self = shared_from_this(), done](const error_code& ec, const std::string& message) {
            if (ec) return done(ec, message);
            if (security_ == security::starttls && !stream_->tls_active()) {
                starttls(status_lambda_t([this, self, done](const error_code& ec2, const std::string& message2) {
                    if (ec2) return done(ec2, message2);
                    reconnect_after_connect(done);
                }));
                return;
            }
            reconnect_after_connect(done);
        });
    }

    void session::reconnect_after_connect(const status_lambda_t& done) {
        const auto finished = [this, self = shared_from_this(), done](const error_code& ec, const std::string& message) {
            if (!ec && on_reconnected_events_) on_reconnected_events_->notify();
            done(ec, message);
        };
        std::optional<std::pair<std::string, std::string>> login;
        std::optional<auth_method> method;
        std::string user, secret;
        {
            std::lock_guard<std::mutex> lock(login_mutex_);
            login = login_;
            method = auth_method_;
            user = auth_user_;
            secret = auth_secret_;
        }
        if (method) {
            begin_authenticate(*method, user, secret, status_lambda_t([this, self = shared_from_this(), finished](const error_code& ec, const std::string& message) {
                if (ec) return finished(ec, message);
                restore_folder(finished);
            }));
            return;
        }
        if (!login) return restore_folder(finished);       // there was no login: only the connection is made again
        const auto cmd = request::create_command<request_connected>(shared_from_this(), login->second,
            status_lambda_t([this, self = shared_from_this(), finished](const error_code& login_ec, const std::string& login_message) {
                if (login_ec) return finished(login_ec, login_message);
                restore_folder(finished);
            }),
            login->first, object::t_capability,
            [](const std::shared_ptr<request>& req, const status::status_t status) {
                if (status == status::ok)
                    if (const auto conn = req->connection_.lock()) conn->authenticated_ = true;
                return true;
            });
        process_command(cmd);
    }

    void session::restore_folder(const status_lambda_t& callback) {
        std::string path;
        {
            std::lock_guard<std::mutex> lock(folders_mutex_);
            path = std::exchange(restore_folder_, {});
        }
        const auto folder = path.empty() ? nullptr : get_folder(path);
        if (!folder || !authenticated_) return callback({}, {});
        process_command(make_select(folder, callback));
    }

    void session::remember_login(const std::string& name, const std::string& args) {
        std::lock_guard<std::mutex> lock(login_mutex_);
        login_.emplace(name, args);
        auth_method_.reset();
        auth_user_.clear();
        auth_secret_.clear();
    }

    void session::remember_authenticate(const auth_method method, const std::string& user, const std::string& secret) {
        std::lock_guard<std::mutex> lock(login_mutex_);
        login_.reset();
        auth_method_ = method;
        auth_user_ = user;
        auth_secret_ = secret;
    }

    void session::auto_reconnect(const bool on, const status_lambda_t& on_reconnected) {
        on_reconnected_ = on_reconnected;
        auto_reconnect_ = on;
        if (!on) reconnect_timer_.cancel();
    }

    bool session::connected() const {
        return stream_->connected();
    }

    bool session::authenticated() const {
        return authenticated_;
    }

    bool session::tls_active() const {
        return stream_->tls_active();
    }

    std::string session::channel_binding() const {
        return stream_ ? stream_->channel_binding_server_end_point() : std::string();
    }

    bool session::enable_compression() {
        return stream_->enable_compression();
    }

    bool session::compressed() const {
        return stream_->compressed();
    }

    bool session::utf8_names() const {
        if (utf8_enabled_) return true;
        // A server that knows only IMAP4rev2 speaks it without ENABLE
        const auto caps = capability_;
        return caps && caps->standard() == "IMAP4rev2" && !caps->has("IMAP4rev1");
    }

    std::shared_ptr<objects::capability> session::capability() const {
        return capability_;
    }

    // ---------------------------------------------------------------- STARTTLS
    void session::starttls(const callback_t& callback) {
        const auto cmd = request::create_command<request_connected>(shared_from_this(), "", callback,
            std::string(const_str_starttls), std::nullopt,
            [this, self = shared_from_this()](const std::shared_ptr<request>& req, const status::status_t status) {
                if (status != status::ok) return true;
                return begin_tls_upgrade(req);
            });
        process_command(cmd);
    }

    bool session::begin_tls_upgrade(const std::shared_ptr<request>& req) {
        if (upgrading_) return false;
        upgrading_ = true;
        tls_request_ = req;
        if (const auto* text = req->status_line_.get_if<std::string>(lexis::arg_t::text)) tls_message_ = *text;
        else tls_message_.clear();
        boost::asio::post(strand_, [this, self = shared_from_this()] { upgrade_tls_step(); });
        return false;       // the callback waits for the end of the handshake and the new CAPABILITY
    }

    void session::upgrade_tls_step() {
        if (!stream_->connected()) {
            const auto req = std::exchange(tls_request_, nullptr);
            upgrading_ = false;
            if (req) req->process_status(make_error_code(errc::not_connected), "The connection is closed.");
            return;
        }
        if (stream_->available() > 0) {
            // The server has sent something after the OK of STARTTLS: it is not encrypted
            const auto req = std::exchange(tls_request_, nullptr);
            close_connection();
            upgrading_ = false;
            if (req) req->process_status(make_error_code(errc::protocol_error), "The server has sent data before the TLS handshake.");
            return;
        }
        stream_->async_upgrade_tls([this, self = shared_from_this()](const error_code& ec) {
            if (ec) {
                const auto req = std::exchange(tls_request_, nullptr);
                close_connection();
                upgrading_ = false;
                if (req) req->process_status(ec, ec.message());
                return;
            }
            capability_.reset();
            utf8_enabled_ = false;
            upgrading_ = false;
            read_paused_ = false;
            async_read();       // the ordinary reading of the answers starts again on the encrypted stream
            // CAPABILITY is asked again before the queued commands and before the callback of STARTTLS
            const auto cap = request::create_command<request>(shared_from_this(), "", status_lambda_t(
                [this, self = shared_from_this()](const error_code& cap_ec, const std::string& cap_message) {
                    complete_starttls(cap_ec, cap_ec ? cap_message : tls_message_);
                }), std::string(const_str_capability), object::t_capability);
            uint32_t token;
            {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                token = ++token_id_;
            }
            awaiting_responses_.emplace(token, cap, command_timeout_);
            write_command(token, cap);
        });
    }

    void session::complete_starttls(const error_code& ec, const std::string& message) {
        upgrading_ = false;
        if (auto req = std::exchange(tls_request_, nullptr))
            req->process_status(ec, message);
    }

    void session::begin_authenticate(const auth_method method, const std::string& user, const std::string& secret,
        const callback_t& callback) {
        const auto cmd = make_authenticate_request(shared_from_this(), method, user, secret, callback,
            [this, method, user, secret](const std::shared_ptr<request>&, const status::status_t status) {
                if (status == status::ok) {
                    authenticated_ = true;
                    remember_authenticate(method, user, secret);
                }
                return true;
            });
        process_command(cmd);
    }

    void session::debug(const bool on) {
        debug_ = on;
    }

    char session::separator() const {
        return separator_;
    }

    void session::separator(const char sep) {
        separator_ = sep;
    }
}
