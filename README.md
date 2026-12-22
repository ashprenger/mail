<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# ashprenger mail

Asynchronous C++20 e-mail clients on Boost.Asio:

* **IMAP** - IMAP4rev2 ([RFC 9051](https://www.rfc-editor.org/rfc/rfc9051)), also IMAP4rev1 servers such as Gmail; implicit TLS and STARTTLS; LOGIN and AUTHENTICATE (PLAIN, LOGIN, XOAUTH2, OAUTHBEARER, SCRAM-SHA-256, CRAM-MD5).
* **Message** - shared message classes (`ashprenger/mail/message/`: `mail::message`, addresses, attachments, MIME), independent of the protocols.
* **SMTP** - sending with STARTTLS or implicit TLS, AUTH PLAIN / LOGIN / XOAUTH2 / OAUTHBEARER / SCRAM-SHA-256, MIME messages
  with attachments and inline pictures, PIPELINING, CHUNKING, SMTPUTF8, DSN, and an outbox with repetitions and a pool of connections.

The user works with objects and structures only: the protocols, the parsing, the queues of the commands and TLS stay
inside of the library. The primary API is asynchronous and returns results to callbacks (`imap::async_domain`,
`smtp::async_domain`); a blocking wrapper is available in `imap::sync_domain` and `smtp::sync_domain`.

```cpp
#include <ashprenger/mail/imap.h>
using namespace ashprenger::mail;

boost::asio::io_context io;
auto conn = imap::connection::create(io, "imap.example.com");
conn->async_connect([&](const error_code& ec, const std::string&) {
    if (!ec) imap::command::login(conn, "user", "password", imap::status_lambda_t([](const error_code& ec, const std::string& text) {
        /* ... */
    }));
});
io.run();
```

## Building

Requirements: a C++20 compiler, CMake 3.21+, Boost (Asio), OpenSSL 1.1.1+ (3.x recommended), zlib, iconv, and the
[System library](../system) (`ashprenger::json`, `ashprenger::streams`, `ashprenger::timed`) either installed or in the folder `../system`.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local          # optional
```

Options: `MAIL_WARNINGS_AS_ERRORS` (CI), `MAIL_SANITIZE=address,undefined` or `thread`, `MAIL_BUILD_TESTS`.

## Using it from CMake

```cmake
find_package(mail 0.1 REQUIRED)
target_link_libraries(my_program PRIVATE ashprenger::imap_client ashprenger::smtp_client)
```

or, with the sources next to the project, `add_subdirectory(mail)` and the same targets.

## Documentation

* [docs/README.md](docs/README.md) - general overview: IMAP, SMTP, message, Raw/Domain APIs, async/sync styles;
* [docs/imap.md](docs/imap.md), [docs/smtp.md](docs/smtp.md), [docs/message.md](docs/message.md), [docs/core.md](docs/core.md) - complete module documentation with examples;
* [examples/README.md](examples/README.md) - small complete examples of the asynchronous and synchronous APIs;
* `docs/user/*.pdf` - guides for the users (built by `docs/build_pdf.sh`).

## Tests

`mail imap` and `mail smtp` run the live tests against a real account; the account is taken from the environment
(`MAIL_IMAP_HOST`, `MAIL_IMAP_USER`, `MAIL_IMAP_PASSWORD`, `MAIL_SMTP_HOST`, `MAIL_SMTP_USER`, `MAIL_SMTP_PASSWORD`,
`MAIL_SMTP_RECIPIENT`), so no credentials are stored in the source;
`tests/tools/run_smtp_local.sh build/mail` and `tests/tools/run_imap_local.sh build/mail` run the SMTP and the IMAP test
against local fake servers. `ctest` runs the offline tests: `imap_lexis`, `smtp_render`, `smtp_message`, `message_parse`
and `smtp_render_python` (all used by CI).

## License

[MIT](LICENSE). The changes are in [CHANGELOG.md](CHANGELOG.md).

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
