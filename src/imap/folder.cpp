// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The folder that has been opened: its state follows what the server tells about it
//

#include <charconv>

#include <ashprenger/mail/imap/object_folder.h>

#include "access.h"
#include "invoke.h"
#include "callback_list.h"
#include "lexis.h"
#include "session.h"

namespace ashprenger::mail::imap {
    namespace {
        uint64_t to_number(const std::string& text) {
            uint64_t value = 0;
            std::from_chars(text.data(), text.data() + text.size(), value);
            return value;
        }
    }

    namespace objects {
        folder::folder(std::shared_ptr<detail::session> session, std::string path)
            : object(t_folder), session_(std::move(session)), path_(std::move(path)) {}

        folder::~folder() = default;

        void folder::on_new_messages(new_messages_callback_t callback) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!callback) {
                    if (on_new_messages_) on_new_messages_->clear();
                    return;
                }
                if (!on_new_messages_) on_new_messages_ = std::make_shared<detail::callback_list<uint32_t>>();
                list = on_new_messages_;
            }
            list->add_permanent(std::move(callback));
        }

        void folder::on_expunged(expunged_callback_t callback) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!callback) {
                    if (on_expunged_) on_expunged_->clear();
                    return;
                }
                if (!on_expunged_) on_expunged_ = std::make_shared<detail::callback_list<uint32_t>>();
                list = on_expunged_;
            }
            list->add_permanent(std::move(callback));
        }

        void folder::on_alert(alert_callback_t callback) {
            std::shared_ptr<detail::callback_list<const std::string&>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!callback) {
                    if (on_alert_) on_alert_->clear();
                    return;
                }
                if (!on_alert_) on_alert_ = std::make_shared<detail::callback_list<const std::string&>>();
                list = on_alert_;
            }
            list->add_permanent(std::move(callback));
        }

        subscription folder::subscribe_new_messages(new_messages_callback_t callback) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!on_new_messages_) on_new_messages_ = std::make_shared<detail::callback_list<uint32_t>>();
                list = on_new_messages_;
            }
            return list->add(std::move(callback));
        }

        subscription folder::subscribe_expunged(expunged_callback_t callback) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!on_expunged_) on_expunged_ = std::make_shared<detail::callback_list<uint32_t>>();
                list = on_expunged_;
            }
            return list->add(std::move(callback));
        }

        subscription folder::subscribe_alert(alert_callback_t callback) {
            std::shared_ptr<detail::callback_list<const std::string&>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                if (!on_alert_) on_alert_ = std::make_shared<detail::callback_list<const std::string&>>();
                list = on_alert_;
            }
            return list->add(std::move(callback));
        }

        void folder::notify_new_messages(const uint32_t count) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                list = on_new_messages_;
            }
            if (list) list->notify(count);
        }

        void folder::notify_expunged(const uint32_t number) {
            std::shared_ptr<detail::callback_list<uint32_t>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                list = on_expunged_;
            }
            if (list) list->notify(number);
        }

        void folder::notify_alert(const std::string& message) {
            std::shared_ptr<detail::callback_list<const std::string&>> list;
            {
                std::lock_guard<std::mutex> lock(data_mutex_);
                list = on_alert_;
            }
            if (list) list->notify(message);
        }

        void folder::activate(const callback_t& callback) {
            if (invalid_) {
                internal::invoke<object>(callback, make_error_code(errc::folder_closed), "The folder has been closed.", nullptr);
                return;
            }
            if (!session_) {
                internal::invoke<object>(callback, make_error_code(errc::not_connected), "There is no connection to the server.", nullptr);
                return;
            }
            session_->activate_folder(shared_from_this(), callback);
        }

        std::string folder::path() const { return path_; }
        bool folder::read_only() const { return read_only_; }
        bool folder::invalid() const { return invalid_; }
        uint32_t folder::exist() const { return exists_; }
        uint32_t folder::recent() const { return recent_; }
        uint32_t folder::unseen() const { return unseen_; }
        uint32_t folder::uid_next() const { return uid_next_; }
        uint32_t folder::uid_validity() const { return uid_validity_; }
        uint64_t folder::highest_mod_seq() const { return highest_mod_seq_; }

        std::string folder::mailbox_id() const {
            std::lock_guard<std::mutex> lock(data_mutex_);
            return mailbox_id_;
        }

        std::vector<std::pair<uint64_t, uint64_t>> folder::vanished() const {
            std::lock_guard<std::mutex> lock(data_mutex_);
            return vanished_;
        }

        std::vector<std::string> folder::flags() {
            std::lock_guard<std::mutex> lock(data_mutex_);
            return flags_;
        }

        std::vector<std::string> folder::permanent_flags() {
            std::lock_guard<std::mutex> lock(data_mutex_);
            return permanent_flags_;
        }
    }

    std::shared_ptr<objects::folder> detail::access::make_folder(const std::shared_ptr<session>& session, const std::string& path,
        const std::vector<lexis::parsed>& data, const lexis::parsed* status) {
        const auto folder = std::shared_ptr<objects::folder>(new objects::folder(session, path));
        update_folder(*folder, data, status);
        return folder;
    }

    void detail::access::invalidate(objects::folder& folder) {
        folder.invalid_ = true;
    }

    // Applies one response, the data mutex must be held. Returns true if the state of the folder has changed.
    bool detail::access::apply(objects::folder& f, const lexis::parsed& item, std::vector<uint32_t>& expunged, std::vector<std::string>& alerts) {
        using lexis::arg_t;
        using rt = lexis::response_type;

        switch (item.type) {
            case rt::ok: { // [ALERT], [READ-ONLY], [UIDNEXT n] ... in the code of a status line
                const auto* code = item.get_if<lexis::text_code>(arg_t::resp_text_code);
                if (!code) return false;
                const auto& name = code->name;
                const uint64_t number = code->args.empty() ? 0 : to_number(code->args.front());

                if (name == "ALERT") {
                    if (const auto* text = item.get_if<std::string>(arg_t::text))
                        alerts.push_back(*text);
                } else if (name == "READ-ONLY") f.read_only_ = true;
                else if (name == "READ-WRITE") f.read_only_ = false;
                else if (name == "UNSEEN") f.unseen_ = static_cast<uint32_t>(number);
                else if (name == "UIDNEXT") f.uid_next_ = static_cast<uint32_t>(number);
                else if (name == "UIDVALIDITY") f.uid_validity_ = static_cast<uint32_t>(number);
                else if (name == "HIGHESTMODSEQ") f.highest_mod_seq_ = number;
                else if (name == "MAILBOXID" && !code->args.empty()) f.mailbox_id_ = code->args.front();
                else if (name == "PERMANENTFLAGS") f.permanent_flags_ = code->args;
                else return false;
                return true;
            }
            case rt::flags:
                if (const auto* list = item.get_if<std::vector<std::string>>(arg_t::string_list)) {
                    f.flags_ = *list;
                    return true;
                }
                return false;
            case rt::exists:
                f.exists_ = static_cast<uint32_t>(item.get<uint64_t>(arg_t::number));
                return true;
            case rt::recent:
                f.recent_ = static_cast<uint32_t>(item.get<uint64_t>(arg_t::number));
                return true;
            case rt::expunge:
                // The messages after the removed one get the numbers shifted, so there is one message less
                if (f.exists_ > 0) --f.exists_;
                expunged.push_back(static_cast<uint32_t>(item.get<uint64_t>(arg_t::nz_number)));
                return false;
            case rt::vanished: {
                // VANISHED (EARLIER) tells about the messages removed in a previous session: they are not counted
                const auto* earlier = item.get_if<bool>(arg_t::keyword);
                const auto* ranges = item.get_if<std::vector<lexis::uid_range>>(arg_t::uid_set);
                if (!ranges) return false;
                if (earlier && *earlier) {
                    for (const auto& range : *ranges) f.vanished_.emplace_back(range.first, range.last);
                    return false;
                }
                uint64_t removed = 0;
                for (const auto& range : *ranges)
                    removed += (range.last >= range.first ? range.last - range.first : range.first - range.last) + 1;
                f.exists_ = removed < f.exists_ ? static_cast<uint32_t>(f.exists_ - removed) : 0;
                return false;
            }
            default:
                return false;
        }
    }

    void detail::access::update_folder(objects::folder& f, const std::vector<lexis::parsed>& data, const lexis::parsed* status) {
        std::vector<uint32_t> expunged;
        std::vector<std::string> alerts;
        bool new_messages = false;
        uint32_t exists = 0;
        {
            std::lock_guard<std::mutex> lock(f.data_mutex_);
            const uint32_t old_exists = f.exists_.load();
            const bool was_init = f.init_;

            if (status) apply(f, *status, expunged, alerts);
            for (const auto& item : data) {
                if (item.type == lexis::response_type::bye) break;
                apply(f, item, expunged, alerts);
            }
            exists = f.exists_.load();
            new_messages = !was_init && exists > old_exists;
            f.init_ = false;
        }

        // The notifications are called without the lock: they may ask the folder for its data
        for (const auto& message : alerts)
            f.notify_alert(message);
        for (const auto id : expunged)
            f.notify_expunged(id);
        if (new_messages)
            f.notify_new_messages(exists);
    }
}
