// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// What the library does with the inner state of the public objects. Every public class that needs it has this
// struct as its friend. The user never sees it.
//

#ifndef ASHPRENGER_MAIL_SMTP_ACCESS_H
#define ASHPRENGER_MAIL_SMTP_ACCESS_H

#include <functional>
#include <memory>
#include <string>

#include <vector>

#include <ashprenger/mail/smtp/connection.h>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/smtp/object_send_result.h>
#include <ashprenger/mail/smtp/object_server_info.h>
#include "message_access.h"

namespace ashprenger::mail::smtp::detail {
    struct reply;
    class session;

    // The shared message module helpers, under the old names of the SMTP details
    using mail::detail::base64_lines_size;
    using mail::detail::data_reader;
    using mail::detail::envelope_address;
    using mail::detail::needs_utf8;
    using mail::detail::rendered;
    using mail::detail::segment;
    using mail::detail::render_options;
    using mail::detail::whole_text;

    struct access {
        using step_t = std::function<void(const error_code&, const std::string& message)>;

        // The inner connection of the one the user has; nullptr for nullptr
        static std::shared_ptr<session> session_of(const std::shared_ptr<connection>& conn);

        // The answer to EHLO
        static std::shared_ptr<server_info> make_server_info(const reply& answer);

        // The steps of the commands; they run inside of a task of the session
        static void step_ehlo(const std::shared_ptr<session>& conn, const std::string& client_name, const step_t& next);
        static void step_starttls(const std::shared_ptr<session>& conn, const step_t& next);

        // The text of the message for the server
        static rendered render(const ::ashprenger::mail::message& mail, const render_options& options) { return mail::detail::access::render(mail, options); }
        // A new Message-ID with the domain of the sender
        static std::string new_message_id(const ::ashprenger::mail::message& mail) { return mail::detail::access::new_message_id(mail); }

        // command::send, but to the given addresses (the ones that a previous try has not delivered to)
        static void send_to(const std::shared_ptr<connection>& conn, const ::ashprenger::mail::message& mail, const std::vector<std::string>& recipients,
            const callback_t& callback);

        // The parts of the result
        static std::shared_ptr<send_result> make_send_result() { return std::shared_ptr<send_result>(new send_result()); }
        static std::vector<std::string>& accepted(send_result& result) { return result.accepted_; }
        static std::vector<rejected_recipient>& rejected(send_result& result) { return result.rejected_; }
        static void set_result(send_result& result, const std::string& message_id, std::uint64_t size, const std::string& server_text) {
            result.message_id_ = message_id;
            result.size_ = size;
            result.server_text_ = server_text;
        }
    };
}

#endif //ASHPRENGER_MAIL_SMTP_ACCESS_H
