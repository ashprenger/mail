<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# Examples

Small, self-contained programs that show the two API styles of the library:

* `message.cpp` - building, parsing, replying to and forwarding a `mail::message`;
* `imap_async.cpp` - the asynchronous IMAP Domain API (`imap::async_domain`);
* `imap_sync.cpp` - the blocking IMAP Domain API (`imap::sync_domain`);
* `smtp_async.cpp` - the asynchronous SMTP Domain API (`smtp::async_domain`);
* `smtp_sync.cpp` - the blocking SMTP Domain API (`smtp::sync_domain`).

The examples use placeholder server names and credentials. Build them with
`-DMAIL_BUILD_EXAMPLES=ON` (see the top-level `CMakeLists.txt`).

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
