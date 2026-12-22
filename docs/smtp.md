<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# Asynchronous SMTP client library

A C++20 client for sending e-mail over SMTP ([RFC 5321](https://www.rfc-editor.org/rfc/rfc5321), message format
[RFC 5322](https://www.rfc-editor.org/rfc/rfc5322), MIME [RFC 2045-2049](https://www.rfc-editor.org/rfc/rfc2045),
STARTTLS [RFC 3207](https://www.rfc-editor.org/rfc/rfc3207), AUTH [RFC 4954](https://www.rfc-editor.org/rfc/rfc4954)).
It is asynchronous (Boost.Asio) and built in the same style as the IMAP client: static command functions, three kinds of
callbacks, objects derived from one base class, errors as `boost::system::error_code`.

* Namespace: `ashprenger::mail::smtp`. Public headers: `include/ashprenger/mail/smtp/` (all at once: `<ashprenger/mail/smtp.h>`),
  the protocol is in `src/smtp/`. Build target: `smtp_client` (static library; it gives its users the `include` folder).
* Depends on: Boost.Asio, OpenSSL, the System library (`stream::tcp_stream`, `timed_object`, `unordered_map`, `json`).
* Two layers: the **Domain API** (`smtp/domain.h`) hides EHLO/STARTTLS/AUTH/SASL; the **Raw API**
  (`smtp/command.h`, `connection::*`) exposes the individual SMTP commands for advanced work. The user builds a
  `mail::message` and calls `domain::send` (or the raw `command::send`).
* Callbacks, errors, the base of the objects, the log and MIME are shared with the IMAP client: [core.md](core.md).
  `debug(true)` sends the dialogue to the log of the library (`mail::set_log_sink`).

## 1. Domain API (recommended)

```cpp
#include <ashprenger/mail/smtp.h>
namespace dom = ashprenger::mail::smtp::domain;

dom::connection_options opts;                 // protection, verify_certificate, proxy, timeouts
auto conn = dom::create_connection(io, "smtp.example.com", std::nullopt, opts);
dom::connect(conn, "user@example.com", "password", smtp::object_lambda_t(
    [&](const smtp::error_code& ec, const std::string&, const std::shared_ptr<smtp::object>&) {
        if (ec) return;
        smtp::message mail;
        mail.from("me@example.com", "Me").to("anna@example.com", "Anna").subject("Hello").text("Hi, Anna!");
        dom::send(conn, mail, [&](const smtp::error_code& ec2, const std::string&, const std::shared_ptr<smtp::object>& obj) {
            if (!ec2) dom::quit(conn);
        });
    }));
```

`domain::connect` performs the whole handshake: connects, sends EHLO, upgrades with STARTTLS when the connection
was created for it, picks the strongest offered SASL mechanism (SCRAM-SHA-256 -> CRAM-MD5 -> PLAIN -> LOGIN) and
authenticates. `domain::connect_oauth` chooses OAUTHBEARER/XOAUTH2. `domain::send` is the high-level sending
function; `domain::classify` maps errors to domain categories. `domain::create_outbox(io, domain::account, ...)`
creates the queued sender whose connections choose the SASL mechanism automatically (the `oauth` flag selects
OAUTHBEARER/XOAUTH2); the raw `smtp::account` remains advanced and can still set `method` explicitly.

### 1.1 Async and sync names

The callback-based Domain API is available as `ashprenger::mail::smtp::async_domain` (`smtp::domain` stays as an
alias). The blocking wrapper lives in `ashprenger::mail::smtp::sync_domain`
(`include/ashprenger/mail/smtp/sync_domain.h`, included by `smtp.h`):

```cpp
smtp::sync_domain::connection conn("smtp.example.com", std::nullopt, {});
conn.connect("user@example.com", "password");
auto result = conn.send(mail);
conn.quit();
```

`sync_domain::connection` and `sync_domain::outbox` own an `asio::io_context` and a worker thread, return results
directly and throw `std::system_error` on failure. Concurrent calls are serialized by an internal mutex. Destructors
perform `disconnect()`/`close()` on the worker thread before stopping it. `sync_domain::outbox` waits for the queue
result including retries. Call sync methods from a normal thread, not from the wrapper's worker thread:
a call from the worker thread throws `errc::invalid_argument` instead of hanging.

## 1a. Raw API: quick start

Use `smtp::command` when you need an explicit protocol step (for example, a particular SASL mechanism):

```cpp
#include <ashprenger/mail/smtp.h>
using namespace ashprenger::mail;

asio::io_context io;
auto conn = smtp::connection::create(io, "smtp.example.com", std::nullopt, smtp::security::starttls);   // port 587

conn->async_connect([&](const smtp::error_code& ec, const std::string&) {
    if (ec) return;
    smtp::command::start(conn, "my-computer.example", smtp::status_lambda_t(nullptr));          // EHLO, STARTTLS, EHLO
    smtp::command::authenticate(conn, smtp::auth_method::plain, "user", "password");

    smtp::message mail;
    mail.from("me@example.com", "Me").to("anna@example.com", "Anna").subject("Hello").text("Hi, Anna!");
    smtp::command::send(conn, mail, smtp::object_lambda_t(
        [](const smtp::error_code& ec, const std::string& text, const std::shared_ptr<smtp::object>& obj) {
            if (ec) { std::cerr << ec.message() << ": " << text << "\n"; return; }
            auto result = std::dynamic_pointer_cast<smtp::send_result>(obj);
            std::cout << "sent, id " << result->message_id() << "\n";
        }));
    smtp::command::quit(conn);
});
io.run();
```

Commands may be given one after another without waiting: they run in the order they were given (see 3).

## 2. Architecture

```
user code
   | smtp::message, smtp::command::xxx(...)            command.h, message.h
   v
command            static functions; each one is a task made of steps (EHLO ... or MAIL, RCPT, DATA ...)
   | connection::enqueue / exchange
   v
connection         task queue, one reply at a time, reply time-out, TLS state, EHLO answer
   | stream::tcp_stream                                 System library
   v
server
```

| File | Role |
|---|---|
| `command.h` + `src/smtp/command.cpp` | Public raw/advanced API. The commands: `start`, `ehlo`, `starttls`, `authenticate`, `send`, `noop`, `reset`, `quit`. |
| `domain.h` + `src/smtp/domain.cpp` | Public Domain API: `create_connection`, `connect`, `connect_oauth`, `send`, `quit`, `classify`; hides STARTTLS/EHLO/SASL details. |
| `connection.h` + `src/smtp/connection.cpp` | Public. The handle of the user; the work is done by `detail::session`. |
| `message/message.h` + `src/message/message.cpp` | Public shared message module (not SMTP): domain `mail::message` builder, replies/forwards, attachments, text helpers; `smtp::message` and `smtp::attachment` are aliases. MIME rendering is private in `src/message/`. |
| `message/raw.h` + `src/message/raw.cpp` | Public raw/advanced message API: `raw::parse`, `raw::render`, custom headers, `transform`, explicit MIME attachments, digest. |
| `object.h`, `object_server_info.h`, `object_send_result.h` + `src/smtp/objects.cpp` | Public. Objects that commands return. |
| `errors.h`, `callbacks.h`, `core.h` | Public. Errors, callbacks, user enums. |
| `outbox.h` + `src/smtp/outbox.cpp` | Public. The queue of outgoing messages: repetitions with a pause, reconnection, a pool of connections. |
| `src/smtp/session.h/.cpp` | Internal: queue of tasks, reading of replies (with limits), STARTTLS switch, debug output; everything on the strand of the stream. |
| `src/message/render.h` | Internal (shared): the rendered message (text segments and files read in blocks), the envelope addresses (IDN). |
| `src/core/sasl.h/.cpp` | Internal: PLAIN, XOAUTH2, OAUTHBEARER, CRAM-MD5, SCRAM-SHA-256 (OpenSSL). |
| `src/smtp/reply.h` | Internal: a reply (`250-...` lines), its parser and the error of a reply code. |
| `src/smtp/access.h` | Internal: `detail::access` (builds `server_info`, the steps EHLO/STARTTLS). Base64 and MIME come from the shared message module (`src/message/mime.h`). |

## 3. Connection

```cpp
static std::shared_ptr<connection> create(io_context&, const std::string& host,
        std::optional<uint16_t> port = nullopt, security = security::tls, bool verify_certificate = true,
        mail::proxy_options proxy = {});            // SOCKS5 / HTTP CONNECT, S8: mail/core/proxy.h
// verify_certificate = false accepts any certificate: only for development and tests
void async_connect(const status_lambda_t& callback);   // connects and waits for the greeting (220)
void disconnect();           bool connected() const;       bool authenticated() const;
bool tls_active() const;     security security() const;    std::shared_ptr<server_info> info() const;
void reply_timeout(duration);                               // default 30 s
void data_timeout(duration);                                // the reply after the whole message, default 10 min
void debug(bool);                                           // prints the dialogue, passwords are hidden
void allow_insecure_auth(bool);                             // security::none: the password may go in the open
```

| `security` | Meaning | Default port |
|---|---|---|
| `tls` | Encrypted from the first byte (implicit TLS, "SMTPS") | 465 |
| `starttls` | Plain at first, encrypted by `command::start` / `starttls` | 587 |
| `none` | Not encrypted; the password goes in the open, so AUTH needs `allow_insecure_auth(true)` | 25 |

* **Tasks.** Every command is a task. Tasks of one connection run one at a time, in the order given; a command made of many
  steps (`send`: MAIL, RCPT..., DATA) is never mixed with another one. A task checks the state when it *starts*, so
  `start`, `authenticate` and `send` can be given at once.
* **Time-out.** A reply that does not come in `reply_timeout` ends the command with `boost::asio::error::timed_out` and
  **closes the connection** (the replies would be out of step). The message goes in blocks, each block has `reply_timeout`;
  the reply after the whole message has `data_timeout` (10 minutes, RFC 5321), so a big message does not need a longer time-out.
* **Limits.** A reply line longer than 64 KiB or a reply of more than 1000 lines closes the connection.
* **Threads.** The session works on the strand of its stream: the io_context may be run by several threads.
* **Not connected.** A command on a closed connection fails with `boost::asio::error::not_connected`.
* **A password and an unencrypted connection.** `authenticate` refuses to send a password when `security::starttls` is
  not encrypted yet (`encryption_required`) and when `security::none` is used without `allow_insecure_auth(true)`
  (`insecure_auth_refused`); `send` refuses a message over an unencrypted `security::starttls` connection. The refusals
  come before the queue of the connection: nothing is written to the network. An unencrypted connection without
  a password (port 25, no AUTH) is used as before.
* The connection must be owned by a `shared_ptr` while commands are in flight.

## 4. Commands (`command.h`)

All are static functions of `smtp::command`; `conn` is `std::shared_ptr<connection>`; the callback is any of the three kinds (5).

| Function | Returns | Notes |
|---|---|---|
| `start(conn, client_name, cb)` | `server_info` | EHLO; for `security::starttls` also STARTTLS and EHLO again. Never continues without encryption if STARTTLS was asked for: `starttls_unsupported`. `client_name` is the name of your computer; if it is empty, the address literal of this side (`[192.0.2.1]`). An old server that answers EHLO with 500/502 gets HELO (`server_info` has no extensions then). |
| `ehlo(conn, client_name, cb)` | `server_info` | EHLO only. |
| `starttls(conn, cb)` | - | STARTTLS only; EHLO must follow. `tls_already_active` if encrypted. |
| `authenticate(conn, method, user, secret, cb)` | - | `auth_method::plain`, `login`, `oauth` (XOAUTH2), `oauthbearer` (RFC 7628) - the secret is the access token for both; `scram_sha256` (the password does not go to the server, and the server must prove that it knows it), `cram_md5` (old servers). Checks that the server offers the method. A password goes only over an encrypted connection: `encryption_required` for an unencrypted `security::starttls`, `insecure_auth_refused` for `security::none` without `allow_insecure_auth(true)`. |
| `send(conn, message, cb)` | `send_result` | Takes the shared `ashprenger::mail::message` (the same type as `smtp::message`): a built message, `reply()`/`forward()`/`resend()`, or a message from `mail::message::parse()`. See 6. |
| `noop`, `reset`, `quit` | - | `reset` is RSET. `quit` closes the connection. |

Order of calls: `async_connect` -> `start` -> `authenticate` -> `send`... -> `quit`.
`not_greeted` is returned when a command needs EHLO first; `already_authenticated` for a second login.

## 5. Callbacks, objects, errors

```cpp
using status_lambda_t = std::function<void(const error_code&, const std::string& message)>;
using object_lambda_t = std::function<void(const error_code&, const std::string& message, const std::shared_ptr<object>&)>;
using json_lambda_t   = std::function<void(const error_code&, const std::string& message, json::object)>;
```

`message` is the text of the server. An empty `error_code` is success.

Objects derive from `smtp::object` (`type()`, `as_json()`):

| Class | `type()` | Content |
|---|---|---|
| `server_info` | `t_server_info` | `unordered_map` extension -> parameters (names in upper case). `domain()`, `greeting()`, `has(name)`, `value(name)`, `starttls()`, `size_limit()`, `auth_methods()`, `supports(auth_method)`. |
| `send_result` | `t_send_result` | `accepted()` (emails), `rejected()` (`{email, code, status, reason}`; `status` is the enhanced code "5.1.1", `temporary()` is true for 4xx), `all_accepted()`, `message_id()`, `size()`, `server_text()`. With `no_recipient_accepted` the object comes too: it has the refusals. |

Errors (`errors.h`, category `smtp`): replies map to `service_unavailable` (421), `temporary_failure` (other 4xx), `permanent_failure`
(other 5xx), `syntax_error`, `bad_sequence`, `authentication_required` (530), `authentication_failed` (534, 535), `tls_required`
(538), `mailbox_unavailable`, `user_not_local`, `exceeded_storage`, `mailbox_name_invalid`, `transaction_failed`; the state:
`not_connected`, `not_greeted`, `already_authenticated`, `tls_already_active`, `starttls_unsupported`, `auth_method_unsupported`,
`invalid_argument`, `message_too_big`, `no_recipient_accepted`, `smtputf8_unsupported`, `protocol_error`,
`encryption_required` (a password or a message would go in the open: call `start()`), `insecure_auth_refused`
(`security::none` without `allow_insecure_auth(true)`). Network errors are Boost errors.
`smtp::temporary(ec)` tells whether the error may pass when the same is tried later (4xx, a lost or refused connection, a time-out).

## 6. Messages (`message.h`)

```cpp
smtp::message m;
m.from("me@example.com", "Me").to("anna@example.com", "Anna").cc("bob@example.com").bcc("boss@example.com")
 .reply_to("support@example.com").subject("Report").text("Plain text").html("<p>The <b>HTML</b> version</p>")
 .attach("data.bin", "application/octet-stream", bytes).attach_file("/path/report.pdf")
 .header("List-Unsubscribe", "<mailto:x@example.com>").priority(smtp::priority::high)
 .attach_inline("logo", "logo.png", "image/png", png)          // <img src="cid:logo"> in the html
 .envelope_from("bounces@example.com")                         // MAIL FROM differs from From:
 .delivery_status({smtp::dsn::failure | smtp::dsn::delay})     // DSN, if the server has it
 .read_receipt()                                               // Disposition-Notification-To
 .transform([](std::string text) { return sign(text); });      // e.g. DKIM: the ready text, changed
```

* `text` and `html` together make `multipart/alternative`; inline parts make `multipart/related` with the html; attachments make
  `multipart/mixed`. National characters in the subject and names are encoded (RFC 2047), in file names by RFC 2231
  (`filename*=utf-8''...`, and encoded words in `name=` for old programs).
* A text in UTF-8 goes as it is (`8bit`) if the server has `8BITMIME`; otherwise as Quoted-Printable when it is mostly ASCII,
  or as Base64. Long header lines are folded at 78 characters where they have a space.
* Addresses: a dot-atom or a quoted user part (`"john smith"@example.com`), a domain or an address literal. National characters:
  the domain goes as Punycode (IDN); a user part with them needs `SMTPUTF8` on the server (`smtputf8_unsupported` otherwise).
* `attach_file` / `attach_inline_file` read the file in blocks while the message is sent: a big file does not take memory. The
  file must not change until then (the sending fails otherwise). With `transform` the files are read into memory.
* `bcc` recipients are not written into the header. The same address in `to`/`cc`/`bcc` is sent once.
* `Date`, `Message-ID` (or the one given by `message_id()`), `MIME-Version` are made by the library.
* `header()` takes only the headers of the user: the names the library makes itself (`Date`, `From`, `To`, `Cc`, `Bcc`,
  `Reply-To`, `Subject`, `Message-ID`, `MIME-Version`, `Content-*`, `Disposition-Notification-To`, `X-Priority`,
  `Importance`, `DKIM-Signature`) and the ones of the servers on the way (`Return-Path`, `Received`) are refused as
  invalid (the name is case-insensitive), so a `Bcc` cannot show the hidden recipients and a `Content-Type` cannot break
  the structure. A signature over the ready text is made by `transform`.
* Text attachments without a character set are marked UTF-8. `attach_file` takes the type from the extension.
* `valid()` / `problem()` tell whether the message can be sent: a sender, at least one recipient, correct e-mail addresses
  (comments and groups of RFC 5322 are not supported), no line breaks in names, subject and headers (header injection), usable file names and types.
  `send` refuses an invalid message with `errc::invalid_argument` **before** anything is sent.
* The text for the server is made by the library when the message is sent; the user does not see it.

### How `send` works

1. Checks the message and the state (the encryption of a `security::starttls` connection, then `not_greeted`), renders the
   message, checks `SIZE` (`message_too_big`).
2. `MAIL FROM:<sender> [SIZE=n] [BODY=8BITMIME] [SMTPUTF8] [RET=... ENVID=...]`.
3. `RCPT TO:<address> [NOTIFY=... ORCPT=...]` for every recipient. A refused recipient (e.g. 550) is remembered; if all are refused
   the transaction is reset (RSET) and `no_recipient_accepted` is returned with the reason of the first one.
4. `DATA`, the text in blocks with dot stuffing, `.`; or, with `CHUNKING`, `BDAT n` blocks without dot stuffing and `BDAT n LAST`.
   The `send_result` lists accepted and refused recipients.

With `PIPELINING` (RFC 2920) MAIL, all RCPT and DATA go in one packet and the replies are read afterwards.

A failure after MAIL is followed by RSET before the next command can start. "Accepted" means the server has taken the message into
its queue; delivery can still fail later (bounce message).

### The outbox (`outbox.h`)

```cpp
smtp::account where {.host = "smtp.example.com", .security = smtp::security::tls, .method = smtp::auth_method::plain,
                     .user = "me@example.com", .secret = password};
auto out = smtp::outbox::create(io, where, 3 /* connections */, {.attempts = 5, .first_delay = 30s});
out->send(message, callback);       // once: send_result, or the last error
```

The outbox opens the connections itself (connect, `start`, `authenticate`), up to the given number at once, and opens a new one when
a connection has been lost. A sending that has failed for a while (`temporary()`) is tried again after
`retry_policy::delay(attempt)` (exponential, not longer than `max_delay`, ±10 %); the recipients refused with 4xx are tried again
without the ones that already have the message; the Message-ID stays the same. Connections without work are closed after
`idle_timeout` (30 s). `close()` finishes the queue and refuses new messages.

## 7. Tests

`tests/live_main.cpp` runs both clients' tests; the SMTP ones are in `tests/smtp_live_test.cpp`.

```
./cmake-build-debug/mail smtp              # a real server (mail.cogniwoven.com 465 and 587; the messages go to the account itself)
./cmake-build-debug/mail smtp-local        # the local fake server (needs it to be running)
tests/tools/run_smtp_local.sh              # starts the fake server, runs smtp-local, checks the messages it has received
```

* **Real server.** Tests TLS and STARTTLS, EHLO, AUTH PLAIN and LOGIN, refusals, the order of commands, three kinds of messages
  (text, national characters with html and three attachments, dot-stuffing with a long line), then checks by IMAP that the
  messages have come (subject encoding, the three attachments, sender, recipient) and removes them from INBOX.
  Outgoing SMTP ports are blocked in some networks; the test then ends with time-outs.
* **Local server** (`tests/tools/fake_smtp_server.py`): TLS on port 2465, STARTTLS on 2587, user `user@example.com`, password
  `secret`, OAuth token `goodtoken`, `SIZE` limit 1 MB, recipients with "reject" in the name refused, with "hang" never answered.
  The TLS port offers PIPELINING, CHUNKING, DSN, SMTPUTF8, 8BITMIME and ENHANCEDSTATUSCODES, the STARTTLS port only 8BITMIME
  (so both ways of sending are tested); port 2521 greets with 421, 2522 has no STARTTLS. Special EHLO names and recipients give
  HELO-only, mixed codes, too long and too many reply lines, 4xx for RCPT and after the data, a connection lost in the data.
  It adds tests of the wrong password, all the SASL ways, partial and total refusal, the size limit, authentication required,
  the time-out, SMTPUTF8 and IDN, DSN, inline parts, a big file by BDAT, the transformation, a certificate that cannot be checked,
  and of the outbox (repetitions, reconnection, three connections).
  `tests/tools/verify_smtp_messages.py` parses the saved messages with the Python `email` package and compares every part
  (decoded subject and names, html, attachments byte by byte, dot-stuffing, headers, CRLF line ends, line length).

* **Offline** (ctest): `smtp_render_test` renders messages with a fixed date and boundaries and compares them with
  `tests/golden/smtp/*.eml` (`smtp_render_test DIR --update` writes them anew); `tests/tools/check_golden_messages.py` reads the
  same files with the Python `email` package. `smtp_message_test` checks without a server the headers that
  `message::header()` refuses and `authenticate` over an unencrypted connection (`insecure_auth_refused`,
  `encryption_required`, `allow_insecure_auth`).

## 8. Known limitations

* Not implemented: `VRFY`, `EXPN`, `BINARYMIME`, SCRAM with channel binding (`-PLUS`), SASLprep of passwords (ASCII passwords are
  not affected), IDNA2008 normalisation of domains (give them in the usual lower-case form).
* Not checked against a real server yet in this environment (the outgoing SMTP ports are closed): only the local fake server.

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
