<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# The common layer of the clients (`mail_core`)

What the IMAP and the SMTP clients share. The public part is in `include/ashprenger/mail/core/`, the rest in `src/core/`
(the user never includes it). CMake target: `ashprenger::mail_core`; both clients link it.

## Public

| Header | Contents |
|---|---|
| `core/errors.h` | `mail::error_code`; `basic_error_category<Errc>` - the category of a client's `errc`, made from `error_category_name(errc)` and `error_text(errc)` next to the enum. |
| `core/callbacks.h` | `status_lambda_t`, `json_lambda_t` (the same in both clients), `basic_object_lambda_t<Object>`, `basic_callback_t<Object>`; the clients define `object_lambda_t` and `callback_t` for their `object`. |
| `core/object.h` | `object_base`: the virtual `as_json()`; `imap::object` and `smtp::object` derive from it and add their `type()`. |
| `message/address.h` | `mail::address {name, email}`; `imap::mail_address` and `smtp::address` are this type. |
| `message/message.h` | Domain API of the shared message: `mail::message` builder, replies/forwards, attachments (`attach(filename, data)` guesses the type), preview/text, `request_delivery_report()`, calendar/vcard helpers. |
| `message/raw.h` | Raw/advanced MIME and header layer (`mail::raw`): `parse`, `render`, custom headers, `transform`, explicit MIME attachments, digest. The raw methods on `mail::message` (`parse/to_raw/serialize/header/...`) are kept for compatibility and are documented as Advanced API; transport details such as `delivery_status(delivery_notification)`, `envelope_from` and `read_receipt` are advanced, while `request_delivery_report()` and `read_receipt(email)` are the Domain forms. |
| `core/log.h` | The log, see below. |
| `core/proxy.h` | `mail::proxy_options` and `mail::proxy_kind` (S8): `none`, `socks5`, `http_connect`; passed to `connection::create` and `smtp::account`. |
| `version.h` | `ASHPRENGER_MAIL_VERSION`, `mail::version`. |

### The log

```cpp
mail::set_log_level(mail::log_level::info);                   // debug by default
mail::set_log_sink([](mail::log_level level, std::string_view source, std::string_view text) {
    my_logger.write(level, source, text);                     // source: "imap" or "smtp"
});                                                            // nullptr: the standard output
```

The dialogue with the server (`connection::debug(true)`) comes at `log_level::debug` as `C: ...` / `S: ...`. Passwords,
tokens and the data of AUTHENTICATE are replaced by `<hidden>` before they reach the log (`A00001 LOGIN <hidden>`,
`AUTH PLAIN <hidden>`). A connection that does not check the certificate writes a warning.

## Internal (`src/core`)

| File | Contents |
|---|---|
| `invoke.h` | `internal::invoke<Object>(callback, ec, text, object)`: calls the callback of any of the three kinds. |
| `logger.h`, `log.cpp` | `internal::log(level, source, text)`, `internal::log_dialogue(...)` with the masking of secrets. |
| `message/` (`mime.*`, `message.cpp`, `render.h`) | The shared message module: `mime::base64_encode/_lines/_decode`, `qp_encode/qp_decode` (Quoted-Printable), `to_utf8(data, charset)` (UTF-8, ASCII, Latin-1 built in, the rest by iconv), `encode_words`/`header_text` (RFC 2047), `decode_header` (B and Q words, any known charset), `parameter(params, name)` (RFC 2231 with continuations); `mail::message` builder and rendering. Public headers: `include/.../message/` (`message.h`, `address.h`, `raw.h`). |

`mime` and the message classes live in `src/message/` and `include/.../message/`: they are not a part of IMAP or SMTP.
IMAP uses MIME for headers and bodies; SMTP uses `mail::message` for sending; both use Base64 for authentication. Dependencies: iconv (`Iconv::Iconv`, a part of the C library on Linux).

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
