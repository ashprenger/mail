// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_MESSAGE_H
#define ASHPRENGER_MAIL_OBJECT_MESSAGE_H

#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>
#include <ashprenger/containers/vector.hpp>

#include <ashprenger/mail/message/address.h>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The address of a person in the header of a message
    using mail_address = mail::address;

    // A part of a message that is a file
    struct attachment {
        std::string part;       // the number of the part in the message, e.g. "2" or "1.3"
        std::string filename;   // in UTF-8 (RFC 2231 and RFC 2047 are decoded); empty if the message does not tell it
        std::string type;       // image/png
        uint64_t size {0};
        std::string disposition;    // "attachment", "inline" or empty, if the message does not tell it
        std::string content_id;     // without <>: an inline picture of the HTML text is "cid:<content_id>"

        // A part that is shown in the text (a picture of HTML), not a file to save
        [[nodiscard]] bool is_inline() const { return disposition == "inline" || (disposition.empty() && !content_id.empty()); }
    };

    // A part of a message fetched by FETCH BODY[...] / BINARY[...] / BINARY.SIZE[...]
    struct fetched_section {
        std::string section;                    // "", "HEADER", "TEXT", "1", "1.2", "1.MIME", "HEADER.FIELDS (FROM)" ...
        bool binary {false};                    // BINARY[...]: the data is decoded
        bool size_only {false};                 // BINARY.SIZE[...]: only the size is present
        std::optional<uint64_t> origin;         // <origin> of a partial fetch
        std::optional<uint64_t> size;           // the value of BINARY.SIZE
        std::optional<std::string> data;        // the raw or decoded data; empty if no data
    };

    // What is known about a message without its body: the flags, the header and the attachments. Which of the
    // data are present depends on what has been asked of FETCH.
    class message : public object {
        friend struct detail::access;

        uint64_t number_ {0};
        std::optional<uint64_t> uid_;
        std::optional<uint64_t> size_;
        std::optional<uint64_t> modseq_;
        std::optional<std::chrono::sys_seconds> savedate_;
        std::optional<std::string> emailid_, threadid_, preview_, snippet_;
        std::optional<std::chrono::sys_seconds> internal_date_;
        std::optional<std::unordered_set<flag::flag_t>> flags_;
        std::unordered_set<std::string> keywords_;

        std::optional<std::string> subject_, date_, message_id_, in_reply_to_;
        std::vector<mail_address> from_, to_, cc_, bcc_, reply_to_;
        std::vector<attachment> attachments_;
        std::optional<std::string> body_;
        std::vector<fetched_section> sections_;
        std::vector<annotation_entry> annotations_;
        std::shared_ptr<const mail::message> content_;     // the parsed message when the body has been fetched

        message() : object(t_message) {}

    public:
        // The number of the message in the folder; it changes when a message before it is removed
        [[nodiscard]] uint64_t number() const;
        // The UID of the message; it never changes
        [[nodiscard]] std::optional<uint64_t> uid() const;
        [[nodiscard]] std::optional<uint64_t> size() const;
        // The modification sequence (CONDSTORE: fetch_item::modseq)
        [[nodiscard]] std::optional<uint64_t> modseq() const;
        // SAVEDATE (RFC 8514), OBJECTID EMAILID/THREADID (RFC 8474), PREVIEW (RFC 8970) and SNIPPET
        [[nodiscard]] std::optional<std::chrono::sys_seconds> savedate() const;
        [[nodiscard]] const std::optional<std::string>& emailid() const;
        [[nodiscard]] const std::optional<std::string>& threadid() const;
        [[nodiscard]] const std::optional<std::string>& preview() const;
        [[nodiscard]] const std::optional<std::string>& snippet() const;
        // When the server has received the message
        [[nodiscard]] std::optional<std::chrono::sys_seconds> internal_date() const;

        // Empty if the flags have not been asked
        [[nodiscard]] bool has_flag(flag::flag_t flag) const;
        [[nodiscard]] bool has_keyword(const std::string& keyword) const;
        [[nodiscard]] const std::unordered_set<std::string>& keywords() const;

        [[nodiscard]] const std::optional<std::string>& subject() const;
        [[nodiscard]] const std::optional<std::string>& date() const;           // the date of the header as it is written
        [[nodiscard]] const std::optional<std::string>& message_id() const;
        [[nodiscard]] const std::optional<std::string>& in_reply_to() const;
        [[nodiscard]] const std::vector<mail_address>& from() const;
        [[nodiscard]] const std::vector<mail_address>& to() const;
        [[nodiscard]] const std::vector<mail_address>& cc() const;
        [[nodiscard]] const std::vector<mail_address>& bcc() const;
        [[nodiscard]] const std::vector<mail_address>& reply_to() const;
        [[nodiscard]] const std::vector<attachment>& attachments() const;
        // The whole message as the server has it (the header and the body, with the transfer encodings as they are
        // written); empty if the body has not been asked (fetch_item::body)
        [[nodiscard]] const std::optional<std::string>& body() const;
        // The sections fetched by BODY[...] / BINARY[...] / BINARY.SIZE[...] in the order of the answer
        [[nodiscard]] const std::vector<fetched_section>& sections() const;
        // ANNOTATE (RFC 5257): the annotation entries fetched by ANNOTATION (...)
        [[nodiscard]] const std::vector<annotation_entry>& annotations() const;
        // The parsed shared message (headers, decoded text/html, attachments with their bytes): present when the
        // whole body (fetch_item::body) or the complete HEADER + TEXT have been fetched
        [[nodiscard]] const std::shared_ptr<const mail::message>& content() const;

        // {"MESSAGE": {"number": 5, "uid": 105, "size": 2048, "flags": [...], "subject": "...", ...}}
        [[nodiscard]] json::object as_json() const override;
    };

    // The messages that FETCH has brought
    class messages : public object, public vector<std::shared_ptr<message>> {
        friend struct detail::access;

        messages() : object(t_messages) {}

    public:
        // {"MESSAGES": [{"MESSAGE": {...}}, ...]}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_MESSAGE_H
