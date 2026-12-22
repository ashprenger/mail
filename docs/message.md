<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# mail::message - complete documentation

`mail::message` is the shared, protocol-independent message model
(`include/ashprenger/mail/message/message.h`). IMAP `FETCH`, SMTP `send`, the `outbox` and the application all work
with the same type.

```cpp
#include <ashprenger/mail/message/message.h>
using namespace ashprenger::mail;
```

## 1. Building a message

```cpp
message mail;
mail.from("me@example.com", "My Name")
    .to("anna@example.com", "Anna")
    .cc("bob@example.com")
    .bcc("archive@example.com")
    .reply_to("support@example.com")
    .subject("Report for May")
    .text("Hello Anna,\nthe report is attached.")
    .html("<p>Hello <b>Anna</b>, the report is attached.</p>")
    .attach("report.pdf", "application/pdf", pdf_bytes)
    .attach_inline("<logo@example.com>", "logo.png", "image/png", png_bytes);
```

* `from`, `to`, `cc`, `bcc`, `reply_to` accept either `(email, name)` or a ready `mail::address{name, email}`:
  `mail.to(address{"Anna", "anna@example.com"});`
* `text` and `html` are alternative bodies; both may be set.
* `attach(filename, type, data)` adds an attachment; `attach(filename, data)` guesses the type from the extension.
* `attach_inline(content_id, filename, type, data)` adds an inline part used by HTML (`cid:<content_id>`).
* `header(name, value)` adds a custom header; reserved and transport headers are refused and reported by
  `problem()`.
* `priority(smtp::priority::high/low)`, `request_delivery_report(true)` and `read_receipt(address)` set optional
  transport options.
* `message_id(id)` sets an explicit `Message-ID`; by default the library generates one.

## 2. Reading the fields

```cpp
const auto& from = mail.from();      // optional<address>
const auto& to = mail.to();          // vector<address>
const auto& cc = mail.cc();
const auto& subject = mail.subject(); // string
const auto& text = mail.text();      // string
const auto& html = mail.html();      // string
const auto& attachments = mail.attachments();
```

`attachments()` returns `mail::attachment` values with `filename`, `content_type`, `content_id`, `disposition`,
`data` and `is_inline()`. Calendar invites (`text/calendar`) and vCards (`text/vcard`) can also be obtained
through `calendar_invites()` and `vcard_contacts()`.

## 3. Replies, forwards and related messages

```cpp
message reply     = original.reply({"Me", "me@example.com"});                   // to the sender
message reply_all = original.reply_all({"Me", "me@example.com"}, "Thanks!");     // also all Cc
message forward   = original.forward({"Me", "me@example.com"},
                                     {"bob@example.com", "Bob"}, "FYI");
message resent    = original.resend({"new@example.com", "New"});                // redirect
message auto_reply = original.auto_reply({"Me", "me@example.com"}, "Out of office");
message draft     = original.draft_copy();
```

* `reply` sets `From` to the account, `To` from `Reply-To`/`From`, prefixes the subject with `Re:`, adds
  `In-Reply-To` and `References`, quotes the original text (`> `) and wraps HTML in `<blockquote>`.
* `reply_all` additionally adds the other participants to `Cc`, without duplicates and without the account itself.
* `forward` prefixes `Fwd: `, includes a forwarded-header block and copies the attachments (inline parts keep
  their `content_id`).
* `resend` keeps the original headers and body but addresses the envelope to the new recipient.
* `auto_reply` adds `Auto-Submitted: auto-replied` and `Auto: Re: ...`.
* `draft_copy` keeps the message suitable for saving into Drafts.

Helpers: `reply_target()` returns where a reply should go; `thread_headers()` returns the `In-Reply-To` /
`References` pair; `trim_quoted()` returns a copy without quoted `>` lines.

## 4. Parsing and rendering

```cpp
// Render to raw MIME and parse it back
std::optional<std::string> raw = mail.to_raw();       // same as serialize()
std::optional<message> parsed = message::parse(raw_mime);
```

`message::parse` understands multipart messages, base64, quoted-printable, RFC 2047 encoded headers, RFC 2231
parameter continuations, charsets and attachment dispositions. Parsed messages can be inspected with the same
getters and sent by SMTP or appended by IMAP.

Presentation helpers:

```cpp
std::string text = parsed->plain_text();     // text, or HTML stripped to text
std::string preview = parsed->preview(120);  // one-line preview
std::string body = parsed->text_or_html();   // text if present, otherwise HTML
```

Copy and filtering helpers: `without_attachments()`, `text_only()`, `metadata_only()`, `strip_inline()`.
`deduplicate_recipients()` removes duplicate addresses from `To`/`Cc`/`Bcc`.

## 5. Attachments and digested data

```cpp
for (const auto& file : parsed->attachments())
    save(file.filename, file.data);

mail.save_attachments("downloads");                 // writes all attachments safely
mail.attach_message(other_mail, "original.eml");    // attach a message as message/rfc822
message as_file = other_mail.as_attachment("other.eml");
std::string hex = mail.compute_digest();            // SHA-256 of the serialized message
```

`parts_of_type("text/calendar")` returns the raw bytes of all parts of that content type.

## 6. Advanced raw operations

For direct MIME/header manipulation use `ashprenger::mail::raw` (`<ashprenger/mail/message/raw.h>`):

```cpp
auto parsed = raw::parse(raw_mime);
auto rendered = raw::render(mail);
raw::header(mail, "X-Tag");
raw::remove_header(mail, "X-Tag");
raw::merge_headers(target, source);
raw::transform(mail, [](const std::string& mime) { return mime; });
raw::digest(mail);
```

The same operations remain available as methods of `mail::message` for compatibility; new code may prefer
`mail::raw` to make the protocol-level intent explicit.

## 7. Example

See [examples/message.cpp](../examples/message.cpp).

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
