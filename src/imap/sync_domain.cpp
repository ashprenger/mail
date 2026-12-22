// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Synchronous wrapper around the asynchronous IMAP Domain API.
//

#include <ashprenger/mail/imap/sync_domain.h>

#include <future>
#include <system_error>
#include <thread>

#include <ashprenger/mail/imap/command.h>

#include "async_runner.h"
#include "sync_call.h"

namespace ashprenger::mail::imap::sync_domain {
    namespace detail = ::ashprenger::mail::detail;
    void notify_handle::reset() noexcept {
        if (handle_) {
            try { handle_->reset(); } catch (...) {}
            handle_.reset();
        }
        runner_.reset();
    }

    connection::connection(const std::string& host, const std::optional<uint16_t> port, const connection_options& options)
        : runner_(std::make_shared<::ashprenger::mail::detail::async_runner>()),
          inner_(async_domain::create_connection(runner_->io(), host, port, options)) {
        runner_->start();
    }

    void connection::ensure_caller_thread() const {
        if (runner_ && runner_->on_worker_thread())
            throw std::system_error(make_error_code(errc::invalid_argument),
                "A synchronous call cannot be made from the worker thread.");
    }

    connection::~connection() {
        if (inner_ && runner_) {
            std::vector<std::shared_ptr<notify_handle>> active;
            for (auto& weak : notify_handles_)
                if (auto handle = weak.lock()) active.push_back(std::move(handle));
            notify_handles_.clear();
            for (auto& handle : active) handle->reset();
            if (!active.empty() && !runner_->on_worker_thread()) {
                try {
                    detail::wait_status([&](status_lambda_t callback) { imap::command::noop(inner_, callback); });
                } catch (...) {}
            }
            try {
                runner_->run_sync([conn = inner_] { conn->disconnect(); });
            } catch (...) {}
        }
        if (runner_) runner_->stop();
    }

    void connection::connect(const std::string& user, const std::string& secret) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::connect(inner_, user, secret, callback); });
    }

    server_details connection::server_info(const server_id& id) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<server_details>([&](auto callback) { async_domain::server_info(inner_, id, callback); });
    }

    // Connection control and folder management: each method validates the caller thread, serializes the call with
    // the mutex and waits for the corresponding asynchronous Domain operation.
    void connection::logout() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::logout(inner_, callback); });
    }

    void connection::reconnect() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::reconnect(inner_, callback); });
    }

    void connection::auto_reconnect(const bool on) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        // auto_reconnect is asynchronous and has no completion; it changes the reconnection policy
        async_domain::auto_reconnect(inner_, on, nullptr);
    }

    void connection::create_folder(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::create_folder(inner_, folder, callback); });
    }

    void connection::create_folder(const folder_ref& parent, const std::string& name) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::create_folder(inner_, parent, name, callback); });
    }

    void connection::remove_folder(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::remove_folder(inner_, folder, callback); });
    }

    void connection::rename_folder(const folder_ref& folder, const folder_ref& new_name) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::rename_folder(inner_, folder, new_name, callback); });
    }

    void connection::subscribe_folder(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::subscribe_folder(inner_, folder, callback); });
    }

    void connection::unsubscribe_folder(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::unsubscribe_folder(inner_, folder, callback); });
    }

    std::shared_ptr<folder_node> connection::list_folders(const folder_tree_options& options) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<folder_node, imap::object>([&](auto callback) { async_domain::list_folders(inner_, options, callback); });
    }

    std::shared_ptr<folder_node> connection::list_children(const std::shared_ptr<folder_node>& parent) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<folder_node, imap::object>([&](auto callback) { async_domain::list_children(inner_, parent, callback); });
    }

    std::shared_ptr<folder_node> connection::list_subscribed() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<folder_node, imap::object>([&](auto callback) { async_domain::list_subscribed(inner_, callback); });
    }

    folder_state connection::refresh_status(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<folder_state>([&](auto callback) { async_domain::refresh_status(inner_, folder, callback); });
    }

    std::shared_ptr<objects::folder> connection::open_folder(const folder_ref& folder, const bool read_only) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<objects::folder, imap::object>([&](auto callback) {
            async_domain::open_folder(inner_, folder, read_only, callback);
        });
    }

    search_result connection::search(const std::shared_ptr<objects::folder>& folder, const search_query& query) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<search_result>([&](auto callback) { async_domain::search(folder, query, callback); });
    }

    sync_result connection::sync(const std::shared_ptr<objects::folder>& folder, const sync_state& since) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<sync_result>([&](auto callback) { async_domain::sync(inner_, folder, since, callback); });
    }

    std::vector<message_info> connection::fetch_summary(const std::shared_ptr<objects::folder>& folder, const message_ref& messages) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::vector<message_info>>([&](auto callback) { async_domain::fetch_summary(folder, messages, callback); });
    }

    std::vector<message_info> connection::fetch_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::vector<message_info>>([&](auto callback) { async_domain::fetch_messages(folder, messages, callback); });
    }

    std::vector<message_info> connection::fetch_headers(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::vector<std::string>& fields) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::vector<message_info>>([&](auto callback) { async_domain::fetch_headers(folder, messages, fields, callback); });
    }

    std::vector<message_info> connection::fetch_attachment(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const attachment& part) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::vector<message_info>>([&](auto callback) { async_domain::fetch_attachment(folder, messages, part, callback); });
    }

    std::string connection::fetch_text(const std::shared_ptr<objects::folder>& folder, const message_ref& message) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::string>([&](auto callback) { async_domain::fetch_text(folder, message, callback); });
    }

    // Message changes: map the semantic operation to STORE/COPY/MOVE/EXPUNGE commands.
    void connection::set_flags(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::initializer_list<flag::flag_t> flags, const bool add) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::set_flags(folder, messages, flags, add, callback); });
    }

    void connection::set_keywords(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const std::initializer_list<std::string> keywords, const bool add) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::set_keywords(folder, messages, keywords, add, callback); });
    }

    void connection::copy_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::copy_messages(folder, messages, destination, callback); });
    }

    void connection::move_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages,
        const folder_ref& destination) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::move_messages(folder, messages, destination, callback); });
    }

    void connection::delete_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::delete_messages(folder, messages, callback); });
    }

    void connection::expunge_folder(const std::shared_ptr<objects::folder>& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::expunge_folder(folder, callback); });
    }

    void connection::expunge_messages(const std::shared_ptr<objects::folder>& folder, const message_ref& messages) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::expunge_messages(folder, messages, callback); });
    }

    void connection::upload_message(const folder_ref& folder, const mail::message& mail) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::upload_message(inner_, folder, mail, callback); });
    }

    void connection::upload_parts(const folder_ref& folder, const std::vector<std::string>& parts) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::upload_parts(inner_, folder, parts, callback); });
    }

    void connection::set_note(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, const std::string& text, const bool shared) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::set_note(folder, messages, text, shared, callback); });
    }

    notes_map connection::get_notes(const std::shared_ptr<objects::folder>& folder, const message_ref& messages, const bool shared) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<notes_map>([&](auto callback) { async_domain::get_notes(folder, messages, shared, callback); });
    }

    void connection::set_folder_note(const folder_ref& folder, const std::string& text) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::set_folder_note(inner_, folder, text, callback); });
    }

    std::optional<std::string> connection::get_folder_note(const folder_ref& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<std::optional<std::string>>([&](auto callback) { async_domain::get_folder_note(inner_, folder, callback); });
    }

    void connection::grant(const folder_ref& folder, const std::string& account, const std::initializer_list<permission> rights) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::grant(inner_, folder, account, rights, callback); });
    }

    void connection::revoke(const folder_ref& folder, const std::string& account, const std::initializer_list<permission> rights) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::revoke(inner_, folder, account, rights, callback); });
    }

    limit_info connection::account_limits() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_value<limit_info>([&](auto callback) { async_domain::account_limits(inner_, callback); });
    }

    std::shared_ptr<found> connection::sort(const std::shared_ptr<objects::folder>& folder, const sort_query& query) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<found, imap::object>([&](auto callback) { async_domain::sort(folder, query, callback); });
    }

    std::shared_ptr<threads> connection::thread(const std::shared_ptr<objects::folder>& folder, const search_criteria& criteria) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return detail::wait_object<threads, imap::object>([&](auto callback) { async_domain::thread(folder, criteria, callback); });
    }

    void connection::reset_collation() {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        detail::wait_status([&](status_lambda_t callback) { async_domain::reset_collation(inner_, callback); });
    }

    void connection::activate(const std::shared_ptr<objects::folder>& folder) {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        if (!folder) throw std::system_error(make_error_code(errc::invalid_argument), "The folder is empty.");
        detail::wait_status([&](status_lambda_t callback) { folder->activate(callback); });
    }

    // Event subscriptions keep their callback interface; the handle is tracked so the destructor can reset it.
    std::shared_ptr<notify_handle> connection::notify(const notify_options& options, notification_callback_t callback) {
        ensure_caller_thread();
        auto inner_handle = std::make_shared<async_domain::notify_handle>(async_domain::notify(inner_, options, std::move(callback)));
        auto handle = std::make_shared<notify_handle>(runner_, std::move(inner_handle));
        std::lock_guard lock(mutex_);
        notify_handles_.push_back(handle);
        return handle;
    }

    bool connection::connected() const {
        ensure_caller_thread();
        std::lock_guard lock(mutex_);
        return inner_ && inner_->connected();
    }
}
