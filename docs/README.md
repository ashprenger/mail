<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# ashprenger mail - documentation overview

`ashprenger mail` is a C++20 e-mail library built on Boost.Asio and the adjacent `ashprenger` system library.
It has three independent parts that share the same core concepts:

| Part | Header | Purpose |
|------|--------|---------|
| **IMAP** | `<ashprenger/mail/imap.h>` | Reading and managing mailboxes (IMAP4rev2 / IMAP4rev1) |
| **SMTP** | `<ashprenger/mail/smtp.h>` | Sending mail (SMTP with TLS/STARTTLS, SASL, outbox) |
| **Message** | `<ashprenger/mail/message/message.h>` | Building, parsing, replying, forwarding and rendering `mail::message` |

The message module is protocol-independent: the same `mail::message` object can be built by hand, parsed from an
IMAP `FETCH`, sent by SMTP, saved to a file or transformed into a MIME document.

## API layers

Every protocol client offers two layers:

* **Raw / Advanced API** - `imap::command::*` and `smtp::command::*` together with the raw object classes and
  protocol enums. Use it when you need exact protocol control, a particular extension or a specific command sequence.
* **Domain API** - `imap::domain` and `smtp::domain`. It hides protocol names, capability checks, option syntax and
  MIME details behind ordinary C++ values and operations such as `open_folder`, `search`, `fetch_summary`,
  `connect`, `send`.

The callback-based Domain API is also available under the explicit alias `async_domain`:

```cpp
using namespace ashprenger::mail;
namespace imap_async = imap::async_domain;
namespace smtp_async = smtp::async_domain;
```

### Asynchronous and synchronous styles

* **Asynchronous**: functions return at once and deliver their result to a callback. You own an `asio::io_context`
  and run `io.run()` (optionally from several threads; every IMAP connection serializes its work on an internal
  strand).
* **Synchronous**: `imap::sync_domain::connection`, `smtp::sync_domain::connection` and
  `smtp::sync_domain::outbox` own an `io_context` and a worker thread. Their methods block, return values directly
  and throw `std::system_error` on failure. Do not call them from the wrapper's own worker thread; ordinary
  threads are fine.

Synchronous wrappers are thin adapters over the asynchronous Domain API: they do not duplicate protocol logic.

See [examples/README.md](../examples/README.md) for small complete programs of both styles.

## Common concepts

### Callbacks
There are three callback kinds, all defined in `<ashprenger/mail/core/callbacks.h>`:

* `status_lambda_t` - receives `(error_code, message)`;
* `object_lambda_t` - receives `(error_code, message, shared_ptr<object>)`;
* `json_lambda_t` - receives `(error_code, message, json::object)`.

`error_code` describes the kind of an error (`ec.message()`); the text `message` is the server's explanation for
the user. Domain functions use typed callbacks instead, for example
`std::function<void(const error_code&, const std::string&, const folder_state&)>`.

### Lifetime and subscriptions
For long-lived events (`connection::on_*`, `subscribe_*`, `folder::on_*`, `domain::notify`) prefer capturing a
`std::weak_ptr` to your owner object in the callback and use the RAII `subscription` / `notify_handle` objects
returned by `subscribe_*` / `notify`. Destroying the handle removes the callback or sends `NOTIFY NONE`.

### Errors
Every protocol has its own `errc` enum (`imap::errc`, `smtp::errc`) with a Boost.System error category. Domain
layers additionally classify errors (`domain::classify`) into portable categories: connection, authentication,
access, timeout, refused and similar.

### Security
TLS from the first byte and STARTTLS are supported by both protocols. Certificate verification is enabled by
default; disable it only for local test servers. Proxy options are shared through `proxy_options`.

### Logging
`mail::set_log_sink(...)` receives the library log; `connection::debug(true)` logs the protocol dialogue.

## Detailed documentation

* [docs/imap.md](imap.md) - complete IMAP client documentation (Raw API, Domain API, sync wrapper, extensions).
* [docs/smtp.md](smtp.md) - complete SMTP client documentation.
* [docs/message.md](message.md) - complete `mail::message` documentation.
* [docs/core.md](core.md) - shared core: callbacks, errors, objects, log, MIME, SASL.
* `docs/user/*.pdf` - user guides generated from `docs/user/*.html`.
* [CHANGELOG.md](../CHANGELOG.md) - history of changes.

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
