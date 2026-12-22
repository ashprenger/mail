// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 08.12.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_FOLDER_H
#define ASHPRENGER_MAIL_IMAP_FOLDER_H

#include <atomic>
#include <functional>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <ashprenger/mail/imap/object.h>
#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/subscription.h>

namespace ashprenger::mail::imap {
    namespace detail {
        class session;
        template <typename... Args> class callback_list;
    }

    namespace objects {
        // A folder that has been opened by SELECT or EXAMINE. The object stays the same for all the commands of the
        // folder and its numbers follow the changes that the server tells about. The commands of a folder select it
        // again by themselves if another folder has been selected in the meantime.
        class folder : public object, public std::enable_shared_from_this<folder> {
        public:
            using new_messages_callback_t = std::function<void(uint32_t count)>;
            using expunged_callback_t = std::function<void(uint32_t number)>;
            using alert_callback_t = std::function<void(const std::string& message)>;

        private:
            friend struct detail::access;

            std::shared_ptr<detail::session> session_;

            bool init_ { true };
            std::string path_;
            std::atomic<bool> invalid_ {false};
            std::atomic<bool> read_only_ {false};

            mutable std::mutex data_mutex_;
            std::vector<std::string> flags_;
            std::vector<std::string> permanent_flags_;
            std::shared_ptr<detail::callback_list<uint32_t>> on_new_messages_;
            std::shared_ptr<detail::callback_list<uint32_t>> on_expunged_;
            std::shared_ptr<detail::callback_list<const std::string&>> on_alert_;

            std::atomic<uint32_t> exists_ {0};
            std::atomic<uint32_t> recent_ {0};
            std::atomic<uint32_t> unseen_ {0};
            std::atomic<uint32_t> uid_next_ {0};
            std::atomic<uint32_t> uid_validity_ {0};
            std::atomic<uint64_t> highest_mod_seq_ {0};
            std::string mailbox_id_;                    // under data_mutex_
            std::vector<std::pair<uint64_t, uint64_t>> vanished_;   // VANISHED (EARLIER) ranges under data_mutex_

            folder(std::shared_ptr<detail::session> session, std::string path);

            // Called by detail::access after the state has been applied, without data_mutex_
            void notify_new_messages(uint32_t count);
            void notify_expunged(uint32_t number);
            void notify_alert(const std::string& message);

        public:
            ~folder() override;

            [[nodiscard]] std::string path() const;
            [[nodiscard]] operator std::string() const { return path(); }
            [[nodiscard]] bool read_only() const;
            // The folder has been closed and cannot be used any more
            [[nodiscard]] bool invalid() const;

            [[nodiscard]] uint32_t exist() const;
            [[nodiscard]] uint32_t recent() const;
            [[nodiscard]] uint32_t unseen() const;
            [[nodiscard]] uint32_t uid_next() const;
            [[nodiscard]] uint32_t uid_validity() const;
            [[nodiscard]] uint64_t highest_mod_seq() const;
            [[nodiscard]] std::vector<std::string> flags();
            [[nodiscard]] std::vector<std::string> permanent_flags();
            // OBJECTID MAILBOXID (RFC 8474); empty if the server has not sent it
            [[nodiscard]] std::string mailbox_id() const;
            // QRESYNC VANISHED (EARLIER): the UID ranges removed since the last sync
            [[nodiscard]] std::vector<std::pair<uint64_t, uint64_t>> vanished() const;

            // Notifications: the callbacks are called without the internal lock, so they may call the folder methods.
            // on_new_messages: the server reports more messages than before (not on the initial SELECT/EXAMINE);
            // the argument is the new total number of messages (folder::exist()).
            // on_* subscribes a callback that lives until nullptr is passed or the folder is destroyed; several
            // callbacks may be subscribed at once. subscribe_* returns a subscription: its destruction/reset()
            // removes only that callback.
            void on_new_messages(new_messages_callback_t callback);
            // on_expunged: one message has been removed; the argument is its sequence number from EXPUNGE
            void on_expunged(expunged_callback_t callback);
            // on_alert: the server has sent [ALERT] with a message for the user
            void on_alert(alert_callback_t callback);
            [[nodiscard]] subscription subscribe_new_messages(new_messages_callback_t callback);
            [[nodiscard]] subscription subscribe_expunged(expunged_callback_t callback);
            [[nodiscard]] subscription subscribe_alert(alert_callback_t callback);

            // Makes this folder the selected one on its connection (SELECT / EXAMINE according to read_only()).
            // After activation the invisible IDLE begins to listen to the folder automatically.
            void activate(const callback_t& callback = status_lambda_t(nullptr));
        };
    }
}

#endif //ASHPRENGER_MAIL_IMAP_FOLDER_H
