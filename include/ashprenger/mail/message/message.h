// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The message that the user sends or reads: the format of a mail message, not a protocol.
//

#ifndef ASHPRENGER_MAIL_MESSAGE_MESSAGE_H
#define ASHPRENGER_MAIL_MESSAGE_MESSAGE_H

#include <ashprenger/mail/message/address.h>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ashprenger::mail {

    // The importance of a message for the reader
    enum class priority { low, normal, high };

    // Delivery status notifications (DSN, RFC 3461): when the servers on the way send a report to the sender.
    // The values are combined with |, e.g. dsn::failure | dsn::delay; dsn::never asks for no report at all.
    namespace dsn {
        constexpr unsigned never = 0;
        constexpr unsigned success = 1;
        constexpr unsigned failure = 2;
        constexpr unsigned delay = 4;
    }

    namespace detail { struct access; }

    // A file that goes with the message
    struct attachment {
        std::string filename;
        std::string content_type;   // image/png
        std::string data;           // the bytes of the file
        // attach_file: the file is read while the message is sent, `data` is empty then
        std::string path;
        std::uintmax_t size {0};    // the size of the file at the time of attach_file
        // An inline part (attach_inline): the html shows it by "cid:" + content_id; empty for a usual attachment
        std::string content_id;
        // The value of Content-Disposition of a received message: "attachment", "inline" or empty
        std::string disposition;
        [[nodiscard]] bool is_inline() const { return disposition == "inline" || (disposition.empty() && !content_id.empty()); }
    };

    // Asks the servers on the way for the reports on the delivery (DSN, RFC 3461). It works if the server of the
    // sender supports DSN (server_info::has("DSN")); otherwise the message is sent without it.
    struct delivery_notification {
        unsigned notify {dsn::failure};     // dsn::success | dsn::failure | dsn::delay, or dsn::never
        bool full_message {false};          // a report has the whole message, not only its header
        std::string envelope_id;            // the identifier that the reports carry (ASCII); empty - none
    };


    // A message that is built by the calls one after another:
    //
    //   mail::message m;
    //   m.from("me@example.com", "Me").to("anna@example.com", "Anna").subject("Hello").text("Hi!");
    //
    // The user needs no knowledge of the format of a mail message: the headers, the MIME structure and the encoding
    // of the national characters are made by the library.
    //
    // Addresses: user@domain, the user part may be quoted ("john smith"@example.com). National characters are allowed:
    // the domain is sent as Punycode (IDN), a user part with them needs a server with SMTPUTF8 (Gmail, Outlook,
    // Yandex, Mail.ru have it), otherwise sending fails with errc::smtputf8_unsupported. Comments and groups of
    // RFC 5322 are not supported in addresses.
    class message {
    public:
        // Takes the whole ready text of the message (CRLF line ends) and returns it changed, e.g. with a signature
        // (DKIM-Signature at the top, S/MIME or PGP around the body). It is called on sending, in the thread of the
        // connection; the files of attach_file are read into memory for it.
        using transform_t = std::function<std::string(std::string text)>;

    private:
        std::optional<address> from_;
        std::vector<address> to_, cc_, bcc_, reply_to_;
        std::string subject_, text_, html_, message_id_;
        std::string date_, in_reply_to_;
        std::vector<attachment> attachments_;
        std::vector<std::pair<std::string, std::string>> headers_;
        mail::priority priority_ {mail::priority::normal};
        std::vector<std::string> problems_;       // what the setters have found wrong
        std::optional<std::string> envelope_from_;
        std::optional<delivery_notification> dsn_;
        std::string read_receipt_;
        transform_t transform_;

    public:
        message& from(const std::string& email, const std::string& name = {});
        message& from(const address& a) { return from(a.email, a.name); }
        message& to(const std::string& email, const std::string& name = {});
        message& to(const address& a) { return to(a.email, a.name); }
        message& cc(const std::string& email, const std::string& name = {});
        message& cc(const address& a) { return cc(a.email, a.name); }
        // The recipients that are not shown in the header of the message
        message& bcc(const std::string& email, const std::string& name = {});
        message& bcc(const address& a) { return bcc(a.email, a.name); }
        message& reply_to(const std::string& email, const std::string& name = {});
        message& reply_to(const address& a) { return reply_to(a.email, a.name); }
        message& subject(const std::string& text);
        // The text of the message; with html() as well, the reader sees the one that his program shows better
        message& text(const std::string& text);
        message& html(const std::string& html);
        message& attach(const std::string& filename, const std::string& content_type, const std::string& data);
        // The content type is guessed from the file name (like attach_file)
        message& attach(const std::string& filename, const std::string& data);
        // The file is read in blocks while the message is sent, so a big file does not take memory; it must not
        // change until then. The type is taken from the extension. A file that cannot be read makes the message invalid.
        message& attach_file(const std::string& path);
        // A picture (or any part) that the html shows inside the text: <img src="cid:logo">, content_id is "logo"
        message& attach_inline(const std::string& content_id, const std::string& filename, const std::string& content_type, const std::string& data);
        message& attach_inline(const std::string& content_id, const std::string& filename, const std::string& data);
        message& attach_inline_file(const std::string& content_id, const std::string& path);
        // Any other header, e.g. "List-Unsubscribe". The headers that the library makes itself (Date, From, To, Cc,
        // Bcc, Reply-To, Subject, Message-ID, MIME-Version, Content-*, Disposition-Notification-To, X-Priority,
        // Importance) and the ones of the servers on the way (Return-Path, Received) are refused: the name is
        // case-insensitive, the message becomes invalid and problem() names the header. A signature over the ready text
        // (DKIM-Signature) is made by transform().
        message& header(const std::string& name, const std::string& value);
        message& priority(mail::priority value);
        // The identifier of the message, e.g. "<abc@example.com>"; it is made by the library if it is not set
        message& message_id(const std::string& id);
        // The address of the envelope (MAIL FROM, the future Return-Path): the reports on undelivered messages go
        // there. It is the address of from() if it is not set; "" is the empty sender (<>) of automatic reports.
        message& envelope_from(const std::string& email);
        // Reports on the delivery from the servers, see delivery_notification
        message& delivery_status(const delivery_notification& request);
        // Domain form of delivery_status: asks for a delivery report (failure reports only unless full_message)
        message& request_delivery_report(bool full_message = false);
        // Asks the program of the reader to confirm that the message has been read (Disposition-Notification-To,
        // RFC 8098); the confirmation goes to the email, to from() if it is empty. Programs often ask the reader first.
        message& read_receipt(const std::string& email = {});
        // A change of the ready text, see transform_t
        message& transform(transform_t hook);

        // Parses the raw text of a mail message (RFC 5322 + MIME): headers, addresses, text/html in UTF-8, decoded
        // attachments. nullopt if the text is empty. A parsed message can be passed to APPEND.
        [[nodiscard]] static std::optional<message> parse(std::string_view raw);

        // A new message that answers this one: From = me, To = Reply-To or From, Subject = "Re: ...",
        // In-Reply-To/References from Message-ID, the text is quoted with "> ". all = true adds the other
        // recipients (To, Cc, the rest of Reply-To) to Cc, without me. body goes before the quoted text.
        [[nodiscard]] message reply(const address& me, bool all = false, const std::string& body = {}) const;
        // Reply to all: the same as reply(me, true, body)
        [[nodiscard]] message reply_all(const address& me, const std::string& body = {}) const;
        // A new message that forwards this one: From = me, To = to, Subject = "Fwd: ...", note and the header of
        // the original before its text, the attachments are copied (inline pictures stay inline).
        [[nodiscard]] message forward(const address& me, const address& to, const std::string& note = {}) const;
        // Redirects this message to another address: the original From/To/Cc headers and the body stay, the
        // original recipients are kept only in the headers, the envelope recipient is `to`.
        [[nodiscard]] message resend(const address& to) const;
        // An automatic answer (Auto-Submitted: auto-replied): reply() with the subject prefixed "Auto: "
        [[nodiscard]] message auto_reply(const address& me, const std::string& body = {}) const;
        // A copy of the message for a draft folder
        [[nodiscard]] message draft_copy() const;

        // The raw MIME text of the message (for saving .eml, APPEND, etc.); nullopt if it cannot be rendered
        [[nodiscard]] std::optional<std::string> to_raw() const;
        // The same; empty if the message cannot be rendered (see problem())
        [[nodiscard]] std::string serialize() const;
        // The plain text: text(), or the HTML with the tags removed when there is no text
        [[nodiscard]] std::string plain_text() const;
        // The same as plain_text, whitespace collapsed, cut to length characters (with "...")
        [[nodiscard]] std::string preview(std::size_t length = 120) const;
        // text() if it is not empty, otherwise html()
        [[nodiscard]] const std::string& text_or_html() const;

        // Copies without attachments / without HTML and attachments / headers and addresses only
        [[nodiscard]] message without_attachments() const;
        [[nodiscard]] message text_only() const;
        [[nodiscard]] message metadata_only() const;

        // Attaches another message as message/rfc822
        message& attach_message(const message& other, const std::string& filename = "message.eml");
        [[nodiscard]] attachment as_attachment(const std::string& filename = "message.eml") const;
        // Removes inline parts (pictures shown in the HTML) from the attachments
        message& strip_inline();
        // Saves the attachments into the directory; returns the paths written (empty if none could be written)
        [[nodiscard]] std::vector<std::string> save_attachments(const std::string& directory) const;
        // The data of the attachments of the given content type (e.g. text/calendar, text/vcard)
        [[nodiscard]] std::vector<std::string> parts_of_type(const std::string& content_type) const;
        // Domain shortcuts for the usual MIME types
        [[nodiscard]] std::vector<std::string> calendar_invites() const;
        [[nodiscard]] std::vector<std::string> vcard_contacts() const;

        // SHA-256 of the serialized message in lower-case hex; empty if the message cannot be rendered
        [[nodiscard]] std::string compute_digest() const;

        // Removes quoted lines (starting with ">") from the text of a copy
        [[nodiscard]] message trim_quoted() const;
        // The address to answer: the first Reply-To, otherwise From
        [[nodiscard]] std::optional<address> reply_target() const;
        // The headers of the conversation for an answer: In-Reply-To and References
        [[nodiscard]] std::vector<std::pair<std::string, std::string>> thread_headers() const;

        // Removes the same address from To, Cc and Bcc (the first occurrence stays)
        message& deduplicate_recipients();
        // Adds a custom header, removes one by name (case-insensitive), gets one
        [[nodiscard]] std::optional<std::string> header(const std::string& name) const;
        message& remove_header(const std::string& name);
        message& merge_headers(const message& other);

        [[nodiscard]] const std::optional<address>& from() const { return from_; }
        [[nodiscard]] const std::vector<address>& to() const { return to_; }
        [[nodiscard]] const std::vector<address>& cc() const { return cc_; }
        [[nodiscard]] const std::vector<address>& bcc() const { return bcc_; }
        [[nodiscard]] const std::vector<address>& reply_to() const { return reply_to_; }
        [[nodiscard]] const std::string& subject() const { return subject_; }
        [[nodiscard]] const std::string& text() const { return text_; }
        [[nodiscard]] const std::string& html() const { return html_; }
        [[nodiscard]] const std::vector<attachment>& attachments() const { return attachments_; }
        [[nodiscard]] const std::string& message_id() const { return message_id_; }
        [[nodiscard]] const std::string& date() const { return date_; }
        [[nodiscard]] const std::string& in_reply_to() const { return in_reply_to_; }
        [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& headers() const { return headers_; }
        [[nodiscard]] const std::optional<std::string>& envelope_from() const { return envelope_from_; }
        [[nodiscard]] const std::optional<delivery_notification>& delivery_status() const { return dsn_; }

        // All the addresses the message goes to: to, cc and bcc
        [[nodiscard]] std::vector<address> recipients() const;

        // True if the message can be sent; problem() tells what is wrong if it cannot
        [[nodiscard]] bool valid() const;
        [[nodiscard]] std::string problem() const;


        // Advanced API (mail/raw.h): parse(); to_raw()/serialize(); header(name, value);
        // remove_header(); merge_headers(); transform(); parts_of_type(); the custom MIME-type
        // overloads of attach()/attach_inline(); delivery_status(delivery_notification).
        // The Domain API above (reply/forward/attach(filename, data)/request_delivery_report/...) hides them.

    private:
        friend struct detail::access;
    };
}

#endif //ASHPRENGER_MAIL_SMTP_MESSAGE_H
