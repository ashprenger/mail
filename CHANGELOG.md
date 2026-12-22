<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/), the versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
- IMAP Domain API: folder management (`create_folder`, `remove_folder`, `rename_folder`, `subscribe_folder`,
  `unsubscribe_folder`), message changes (`set_flags`, `set_keywords`, `copy_messages`, `move_messages`,
  `delete_messages`, `expunge_folder`, `expunge_messages`), connection control (`logout`, `reconnect`,
  `auto_reconnect`), and the same operations in the synchronous wrapper.
- Shared `src/core/sync_call.h` for the synchronous wrappers; `async_runner::run_sync` refuses to run after stop.
- `imap::async_domain::open_folder` (select/examine with a domain folder object) and `imap::domain::server_id`
  overload of `server_info`; the synchronous wrappers use them.
- Live-test credentials are read from environment variables instead of being stored in the source; the live-test entry point is `tests/live_main.cpp`.
- Synchronous wrappers for the Domain API: `imap::sync_domain::connection` and `smtp::sync_domain::connection` /
  `smtp::sync_domain::outbox` block and throw `std::system_error`; the callback-based APIs have explicit aliases
  `imap::async_domain` and `smtp::async_domain` (`domain` remains as an alias).
- IMAP: the remaining extensions except IDLE and NOTIFY: full CONDSTORE/QRESYNC (SELECT/EXAMINE parameters
  `CONDSTORE`/`QRESYNC`, FETCH `CHANGEDSINCE`, STORE `UNCHANGEDSINCE` with `errc::modified`, `search_criteria::modseq()`,
  `folder::vanished()`), LISTRIGHTS (`list_rights` object), COMPARATOR/I18NLEVEL=2 (`comparator` object),
  ANNOTATE leftovers (`SELECT (ANNOTATE)`, SORT `ANNOTATION`, ACL right `annotate`), CREATE-SPECIAL-USE, URL-PARTIAL
  in CATENATE URLs, SORT=DISPLAY (`sort_key::display` = DISPLAYFROM, `display_to` = DISPLAYTO), ESORT (`sort` with
  `search::returns_t`), CONTEXT=SEARCH (`ret::context`/`ret::update`, `command::cancelupdate`), WITHIN
  (`search_criteria::older()`/`younger()`), SAVEDATE (`fetch_item::savedate`, `saved_before/on/since`), OBJECTID
  (`fetch_item::emailid`/`threadid`, `folder::mailbox_id()`, `status_item::mailbox_id`, `EMAILID`/`THREADID` search),
  PREVIEW and SNIPPET fetch items, and SCRAM-SHA-256-PLUS channel binding (`auth_method::scram_sha256_plus`,
  `tls-server-end-point`). Fake server and tests cover them; the real Dovecot test runs the supported subset.
- IMAP: COMPRESS=DEFLATE (RFC 4978) with a real raw-DEFLATE (zlib) layer around the stream after `COMPRESS DEFLATE`;
  LANGUAGE (RFC 5255) with `languages` object; ANNOTATE (RFC 5257) in FETCH/STORE/SEARCH/APPEND with
  `message::annotations()`; CONVERT (RFC 5259) with `conversions`/`convert` (`converted`, `BINARY`, `BINARY.SIZE`,
  `AVAILABLECONVERSIONS`, `BODYPARTSTRUCTURE`). Fake server and tests cover all four; capability checks added for
  `COMPRESS=DEFLATE`, `LANGUAGE`, `ANNOTATE-EXPERIMENT-1`, `CONVERT`.
- IMAP: UIDPLUS results as `uidplus` (`APPENDUID` for APPEND/CATENATE/MULTIAPPEND, `COPYUID` for COPY/MOVE, including
  `source_uids`/`destination_uids`/`appended_uids`); CATENATE (RFC 4469) with `TEXT` and `URL` parts; MULTIAPPEND
  (RFC 3502) with per-message flags/keywords/date; LIST-EXTENDED `RETURN (METADATA (...))` and `folder_node::rights()` /
  `metadata()` attached from `MYRIGHTS`/`METADATA` responses; capability checks for `CATENATE` and `MULTIAPPEND`.
- IMAP: capability checks before commands: capabilities are synced from the greeting, `CAPABILITY`, `* CAPABILITY`
  and `[CAPABILITY ...]` status codes; unsupported extension/feature or protocol revision returns
  `errc::capability_missing` before anything is sent; `LOGINDISABLED` gives `login_disabled`; an AUTH mechanism not
  advertised gives `auth_method_unsupported`. Checks cover ID, NAMESPACE, ENABLE, MOVE, UNSELECT, UIDPLUS, LIST-EXTENDED/
  LIST-STATUS/SPECIAL-USE, ACL, QUOTA, METADATA, SORT, THREAD, ESEARCH/SEARCHRES/PARTIAL, BINARY, CONDSTORE and AUTH=...
- IMAP: complete FETCH sections: `fetch_section` with `BODY.PEEK`/`BODY` (whole, `HEADER`, `TEXT`, `MIME`,
  `HEADER.FIELDS`/`HEADER.FIELDS.NOT`, numbered parts), partial `<origin.count>`, `BINARY`/`BINARY.PEEK`/`BINARY.SIZE` and
  `fetch_item::modseq`; `imap::message::sections()`, `fetched_section`, `modseq()`; full body or HEADER+TEXT is parsed
  into `imap::message::content()`.
- Shared message module: `mail::message::reply(me, all, body)`, `reply_all`, `forward(me, to, note)`, `resend(to)`
  (redirect keeping headers), `auto_reply`, `draft_copy`; `to_raw`/`serialize`, `plain_text`/`preview`/`text_or_html`,
  `without_attachments`/`text_only`/`metadata_only`, `attach_message`/`as_attachment`, `strip_inline`,
  `save_attachments`, `parts_of_type`, `compute_digest`, `trim_quoted`, `reply_target`, `thread_headers`,
  `deduplicate_recipients`, `header(name)`, `remove_header`, `merge_headers`.
- Shared message module: `mail::message::parse(raw)` parses RFC 5322 + MIME into a `mail::message`: decoded
  headers/addresses, UTF-8 text/html, transfer-decoded attachments (`attachment::data`, `disposition`, `content_id`),
  `date()`, `in_reply_to()`, `headers()`.
- IMAP: `command::append(conn, folder, message, [flags, keywords, date], cb)` puts a `mail::message` into a folder
  (rendered by the shared message module, sent as a literal).
- IMAP: `fetch_item::body` now also fills `imap::message::content()` — the parsed `mail::message` with decoded
  text/html and attachments.
- IMAP: ESEARCH (RFC 4731): `command::search(..., search::returns_t{...}, ...)` with `RETURN (MIN MAX ALL COUNT)`
  and `found::tag()`, `is_uid()`, `min()`, `max()`, `count()`; SEARCHRES (`RETURN (SAVE)` and `search_criteria::saved()`
  / `$`); PARTIAL (RFC 9394) with `search::partial_range` and `found::partials()`. LIST-STATUS (RFC 5819):
  `list(..., returns, status_items, cb)` attaches `folder_status` to `folder_node::status()`.
- IMAP: STARTTLS: `imap::security` (`tls`, `starttls`, `none`), `connection::create(..., security, ...)`,
  `connection::tls_active()`, `command::starttls` (upgrades the connection, asks CAPABILITY again, reconnects with
  STARTTLS); login/AUTHENTICATE are refused with `encryption_required` until encrypted.
- IMAP: `command::authenticate(conn, auth_method, name, secret, cb)` — SASL PLAIN, LOGIN, XOAUTH2, OAUTHBEARER,
  SCRAM-SHA-256, CRAM-MD5 with SASL-IR or continuation fallback; `authenticate_plain` / `authenticate_oauth` remain.
- Shared message module: `include/ashprenger/mail/message/` and `src/message/` hold `mail::message`,
  `mail::address`, `mail::attachment`, MIME/base64/QP/RFC 2047/2231 and the message renderer; `smtp::message` and the
  other old SMTP names are aliases. The forwarding headers `core/address.h` and `include/ashprenger/mail/message.h` are removed.
- IMAP: LIST and LSUB return the root `folder_node` of the folder tree (`is_root()`); its children are the top-level
  folders, every node is iterated directly, has `parent()`, `depth()`, `name()` / `operator std::string` (the full
  path). A parent missing in the LIST answer is made as a synthetic node. `folder_list` is removed.
  `folder_ref`: the commands that take a folder name accept a string, a `folder_node` node (including the root) or a
  `folder_status`; `create(conn, parent, name, cb)` and `folder_ref::child` / `operator/` build a child path.
- SMTP: `connection::allow_insecure_auth(true)` (and `account::allow_insecure_auth` for the outbox). With
  `security::none` a password is not sent until it is set: `authenticate` fails with `errc::insecure_auth_refused`
  before anything goes to the network.

### Changed
- IMAP: `folder_node` no longer inherits `unordered_set<attribute_t>` (the node is the container of its subfolders);
  the attributes are available by `contains()`, `attributes()` and the named methods. The folder arguments of the
  commands are `folder_ref` (a string still converts to it).
- SMTP: `message::header()` refuses the names that the library or the servers make themselves (`From`, `To`, `Cc`, `Bcc`,
  `Subject`, `Date`, `Message-ID`, `MIME-Version`, `Content-*`, `Disposition-Notification-To`, `X-Priority`, `Importance`,
  `DKIM-Signature`, `Return-Path`, `Received`; case-insensitive): the message becomes invalid and `problem()` names the
  header, so a `Bcc` cannot show the hidden recipients and a `Content-Type` cannot break the MIME structure.
- SMTP: `send` on an unencrypted `security::starttls` connection reports `encryption_required` even before the greeting:
  the missing encryption comes first, the message never goes in the open.

### Fixed
- Synchronous Domain wrappers now use a shared `async_runner` (safe detach on the worker thread), serialize
  `disconnect()`/`close()` on the worker before stopping it, serialize concurrent calls with a mutex, and keep the
  worker alive while a `sync_domain::notify_handle` exists. Calls from the worker thread now throw
  `errc::invalid_argument`; active notify handles are reset (and `NOTIFY NONE` is flushed with a `NOOP`) before the
  synchronous connection disconnects.
- IMAP: the whole message is read from `BODY.PEEK[]`, `RFC822` and `RFC822.TEXT`, and from the same items written with a
  space (`BODY []`, `BODY.PEEK []`); `BODY[HEADER]` and `RFC822.HEADER` are still not the whole message.
- SMTP tests: the STARTTLS test of an 8bit text by `DATA` starts and logs in on its connection (the server has no
  `CHUNKING`); a message sent before the login is reported as `authentication_required`.

## [0.1.0] - 2026-12-11

The first version.

### Added
- IMAP client (IMAP4rev2, IMAP4rev1 compatible): folders, search, fetch of headers, flags, copy and move, quota, ACL,
  metadata, threads; literals (LITERAL+ / LITERAL-); debug output with hidden passwords.
- SMTP client: STARTTLS and implicit TLS, AUTH PLAIN / LOGIN / XOAUTH2, MIME messages with attachments.
- Public headers in `include/ashprenger/mail/` (`imap.h`, `smtp.h`); the protocols are hidden in `src`.
- The common layer `mail_core`: callbacks, errors, objects, addresses, the log (`set_log_sink`, `set_log_level`), MIME
  (Base64, Quoted-Printable, RFC 2047, RFC 2231, character sets to UTF-8).
- TLS: the certificate of the server is checked with the root certificates of the system; `verify_certificate = false`
  for development.
- Installation and `find_package(mail)`; CI on GitHub Actions; MIT license.
- IMAP: `connection::reconnect()` and `auto_reconnect()` (log in again and select the folder that was selected); a long
  set of messages is sent in parts.
- IMAP: names of folders in UTF-8 (modified UTF-7 on the wire when needed); subjects, names and file names decoded
  (RFC 2047, RFC 2231); `attachment::disposition`, `content_id`, `is_inline()`; `found` keeps ranges.
- Tests without an account: the fake IMAP server (`tests/tools/run_imap_local.sh`) and the lexer test (CTest).
- SMTP: PIPELINING, CHUNKING (BDAT), 8BITMIME, SMTPUTF8 and IDN (Punycode), HELO for old servers, enhanced status codes,
  DSN, `envelope_from`, read receipts; AUTH OAUTHBEARER, SCRAM-SHA-256, CRAM-MD5; Quoted-Printable texts, inline parts
  (`attach_inline`, multipart/related), folded headers, RFC 2231 file names, files read in blocks while sending,
  `message::transform` (a hook for DKIM / S/MIME); limits of a reply, `data_timeout`, a strand per connection.
- SMTP: `outbox` - a queue with repetitions (exponential pause), reconnection and a pool of connections; `smtp::temporary()`.
- SMTP tests: a richer fake server (421, 4xx, lost connections, strange replies, no STARTTLS, unchecked certificate) and the
  golden tests of the message text (CTest).

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
