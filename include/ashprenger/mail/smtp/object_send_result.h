// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the result of sending a message.
//

#ifndef ASHPRENGER_MAIL_SMTP_OBJECT_SEND_RESULT_H
#define ASHPRENGER_MAIL_SMTP_OBJECT_SEND_RESULT_H

#include <string>
#include <vector>
#include <ashprenger/mail/smtp/object.h>

namespace ashprenger::mail::smtp {
    namespace detail { struct access; }

    // A recipient that the server has refused
    struct rejected_recipient {
        std::string email;
        int code {0};               // the code of the reply of the server, e.g. 550
        std::string status;         // the enhanced code (RFC 3463), e.g. "5.1.1"; empty if the server has not given it
        std::string reason;         // the text of the server
        // 4xx: the server may take the recipient later (send_with_retry and outbox try it again)
        [[nodiscard]] bool temporary() const { return code >= 400 && code < 500; }
    };

    // The server has accepted the message for the recipients that are in accepted(). The recipients in rejected()
    // have not got it. "Accepted" means that the server takes the care of the delivery, not that the message is read.
    class send_result : public object {
        friend class command;
        friend struct detail::access;

        std::vector<std::string> accepted_;
        std::vector<rejected_recipient> rejected_;
        std::string message_id_;
        std::string server_text_;
        uint64_t size_ {0};

        send_result() : object(t_send_result) {}

    public:
        // {"SEND_RESULT": {"message_id": "...", "size": 1234, "accepted": [...], "rejected": [{"email", "code", "status", "reason"}], "server": "..."}}
        [[nodiscard]] json::object as_json() const override;

        [[nodiscard]] const std::vector<std::string>& accepted() const;
        [[nodiscard]] const std::vector<rejected_recipient>& rejected() const;
        // True if no recipient has been refused
        [[nodiscard]] bool all_accepted() const;
        // The identifier that the message has in its header
        [[nodiscard]] const std::string& message_id() const;
        // The size of the message in bytes
        [[nodiscard]] uint64_t size() const;
        // What the server has said when it took the message (often it contains the number of the message in its queue)
        [[nodiscard]] const std::string& server_text() const;
    };
}

#endif //ASHPRENGER_MAIL_SMTP_OBJECT_SEND_RESULT_H
