<!-- Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com> -->

# Asynchronous IMAP client library

A C++20 client for IMAP4rev2 ([RFC 9051](https://www.rfc-editor.org/rfc/rfc9051)) that also speaks IMAP4rev1
(RFC 3501, e.g. Gmail). It is asynchronous (Boost.Asio), parses every server response into typed structures and gives
the user a protocol-neutral API: enums, objects and callbacks instead of protocol strings.

* Namespace: `ashprenger::mail::imap` (objects of the folder in `imap::objects`).
* Depends on: Boost.Asio, OpenSSL, and the System library (`ashprenger::json`, `stream`, `timed`, container wrappers) - see
  `system/docs/system.md`.
* Public headers: `include/ashprenger/mail/imap/` (all of them at once: `<ashprenger/mail/imap.h>`). They contain only
  objects, structures, enums and the command functions; the protocol (lexer, queue, streams, timers) is in `src/imap/` and
  is not visible to the user.
* Build target `imap_client` (static library; it gives its users the `include` folder), `mail` (the live test program).
* Rev1-only parts are marked `// RFC 3501 only` in the code.
* Callbacks, errors, the base of the objects, the log and MIME are shared with the SMTP client: [core.md](core.md).
  `debug(true)` sends the dialogue to the log of the library (`mail::set_log_sink`).

## 1. Quick start

```cpp
#include <ashprenger/mail/imap.h>
using namespace ashprenger::mail;

asio::io_context io;
auto conn = imap::connection::create(io, "imap.example.com");          // port 993, TLS
conn->async_connect(imap::status_lambda_t([&](const imap::error_code& ec, const std::string&) {
    if (ec) return;
    imap::command::login(conn, "user", "password", imap::status_lambda_t(
        [&](const imap::error_code& ec, const std::string& text) {
            if (ec) { std::cerr << ec.message() << ": " << text; return; }

            imap::command::examine(conn, "INBOX", imap::object_lambda_t(
                [&](const imap::error_code& ec, const std::string&, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return;
                    auto folder = std::dynamic_pointer_cast<imap::objects::folder>(obj);
                    imap::command::search(folder, imap::search_criteria::without_flag(imap::flag::seen),
                        imap::object_lambda_t([](const imap::error_code& ec, const std::string&, const auto& obj) {
                            auto found = std::dynamic_pointer_cast<imap::found>(obj);
                            // *found is a container of UIDs
                        }));
                }));
        }));
}));
io.run();
```

Every command is a static function of `imap::command`; it never blocks and returns nothing. The result comes
to the callback.

## 2. Architecture

```
user code                                     public: include/ashprenger/mail/imap
   |  imap::command::xxx(conn | folder, ...)  static functions (command.h); imap::connection is a handle
   v
detail::request  (timed_object)               builds the text, owns the callback, processes the answer
   |  detail::session::process_command        checks the state, queues, switches the folder
   v
detail::session                               socket, reader, command queue, folder registry
   |  stream::tcp_stream                      System library
   v
server

answer: lines -> lexis (typed parse) -> detail::access (builds the object) -> callback(error_code, text, object | json)
```

Layers:

| Layer | Files | Role |
|---|---|---|
| Objects (public) | `include/.../imap/object*.h`; `src/imap/objects_*.cpp`, `folder.cpp` | What the user receives. All derive from `object`. |
| Domain API (public) | `include/.../imap/domain.h`; `src/imap/domain.cpp` | High-level actions for the users: connect/tree/status/query/fetch/notes/ACL/sort/thread; hides the protocol options. |
| Raw API (public, advanced) | `include/.../imap/command.h`; `src/imap/command*.cpp`, `command_internal.h` | One static function per IMAP command, grouped by kind. |
| Connection (public) | `include/.../imap/connection.h`; `src/imap/connection.cpp` | The handle of the user; everything is done by `detail::session`. |
| User-facing vocabulary (public) | `core.h`, `message_set.h`, `search_criteria.h`, `acl_rights.h`, `errors.h`, `callbacks.h`, `folder_path.h` | Enums, builders, errors, callbacks. |
| Shared message module (public) | `include/.../message/` (`message.h`, `address.h`); `src/message/` (`mime`, rendering) | What is not a protocol: `mail::message`, attachments, addresses, MIME encodings. |
| Lexer/parser (internal) | `src/imap/lexis.h/.cpp` | Turns a response line into a tree, then into typed structures by a table of rules. |
| Session, requests (internal) | `src/imap/session.h/.cpp`, `request.h/.cpp`, `callback_list.h` | Session state, queue, auto folder switching, unsolicited data, callbacks, the text and the answer of each command. |
| Building of objects (internal) | `src/imap/access.h` | `detail::access`: the only friend of the public classes; builds them from the parsed answers. |
| Internal tables | `src/imap/keywords.h` | Names of keywords, response-code table. |

## 3. Connection

```cpp
static std::shared_ptr<connection> connection::create(io_context&, const std::string& host,
        std::optional<uint16_t> port = nullopt, bool ssl = true, bool verify_certificate = true,
        mail::proxy_options proxy = {});            // SOCKS5 / HTTP CONNECT, S8: mail/core/proxy.h
static std::shared_ptr<connection> connection::create(io_context&, const std::string& host,
        std::optional<uint16_t> port, security security, bool verify_certificate = true,
        mail::proxy_options proxy = {});            // security::tls (993), starttls (143), none (143)
// verify_certificate = false accepts any certificate: only for development and tests
void async_connect(const status_lambda_t& callback);
void disconnect();
[[nodiscard]] bool tls_active() const;
void reconnect(const status_lambda_t& callback);                 // connect, log in, select again
void auto_reconnect(bool on, const status_lambda_t& on_reconnected = nullptr);
void command_timeout(std::chrono::steady_clock::duration timeout);   // overall wait per command, default 10 s
std::chrono::steady_clock::duration command_timeout() const;
bool connected() const;        bool authenticated() const;
std::shared_ptr<objects::capability> capability() const;   // as the server last announced it
char separator() const;        void separator(char);
void debug(bool);              // prints the dialogue (off by default), LOGIN and AUTHENTICATE arguments are hidden
```

* Default port: 993 with `security::tls` (or `ssl = true`), 143 with `security::starttls` / `security::none`.
  With `security::starttls` call `command::starttls` after `async_connect`: it switches to TLS, discards the old
  capabilities and asks `CAPABILITY` again before the callback and the next queued command. Login and AUTHENTICATE
  are refused with `encryption_required` until the connection is encrypted. `reconnect` repeats STARTTLS as well.
* The connection must be owned by a `shared_ptr` while commands are in flight.
* **Capabilities before commands.** The capabilities are taken from the greeting, `CAPABILITY`, `* CAPABILITY` and `[CAPABILITY ...]` of the status lines (e.g. after `LOGIN`/`STARTTLS`). Extension commands and options are checked before sending: if the server (or the protocol revision, e.g. `IMAP4rev1` without `MOVE`) does not support the capability, the callback gets `capability_missing`; `LOGIN` disabled by `LOGINDISABLED` gives `login_disabled`; an AUTH mechanism not advertised gives `auth_method_unsupported`. The rules per capability: `ID`, `NAMESPACE`, `ENABLE`, `MOVE`, `UNSELECT`, `UIDPLUS`, `LIST-EXTENDED`/`LIST-STATUS`/`SPECIAL-USE`, `ACL`, `QUOTA`, `METADATA`, `SORT`, `THREAD=...`, `ESEARCH`/`SEARCHRES`/`PARTIAL`, `BINARY`, `CONDSTORE`, `AUTH=...`, `CATENATE`, `MULTIAPPEND`. Known IMAP4rev2 base features are allowed without a separate token.
* **One command is in flight at a time.** Further commands wait in a queue and are sent in order.
* A command has an overall time-out (default 10 seconds, `command_timeout`); when it expires the command and the queued commands fail with `errc::timeout`, the connection is closed and `on_disconnected(timeout, ...)` is called.
* A `NOOP` is sent every 10 minutes (`default_noop_timeout`) to keep the session alive when no IDLE is active.
* **Invisible auto-IDLE.** After a folder is selected the session automatically sends `IDLE` (if the server has the
  `IDLE` capability), stops it with `DONE` before every command and starts it again when the queue is empty; the
  periodic refresh (`DONE` + `IDLE` every 25 minutes) and NOOP timer during IDLE are internal. Untagged updates are
  applied to the selected folder (`on_new_messages`, `on_expunged`, `on_alert`). `connection::auto_idle(false)`
  disables it for raw/advanced scenarios (manual IDLE or NOTIFY). `folder::activate(cb)` makes the folder the selected
  one on its connection (SELECT/EXAMINE according to `read_only()`); the invisible IDLE then listens to it.
* Server data that arrives when no command is waiting (EXISTS, EXPUNGE, FLAGS, ...) is routed to the current folder.
* Literals (`{N}`) in answers are read correctly, also for text with line breaks.
* The state machine refuses commands that do not fit the state (see Errors): login-type commands after login
  (`already_logged_in`), authenticated commands before it (`not_logged_in`), commands on a closed folder (`folder_closed`).

### Notifications

`connection::on_bye(cb)` is called when the server sends an untagged `BYE` with its text (also during `LOGOUT`).
`connection::on_disconnected(cb)` is called after the connection has been lost or closed and before the first
`auto_reconnect` attempt; `cb(reason, message)` gets `disconnect_reason::{bye, network, timeout, closed}` and the text of
the server/error. Pass `nullptr` to clear a callback.

A folder (`objects::folder`) has the callbacks `on_new_messages(cb)` (`cb(total)` when `EXISTS` reports more messages
than before; not called for the initial `SELECT`/`EXAMINE`), `on_expunged(cb)` (`cb(sequence_number)` for every
`EXPUNGE`) and `on_alert(cb)` (`cb(message)` for `[ALERT]`). The callbacks are called without the internal folder lock.

`on_bye`, `on_disconnected`, `on_new_messages`, `on_expunged` and `on_alert` keep the callback until `nullptr` is
passed (or the object is destroyed); several callbacks may be subscribed at once. The `subscribe_bye`,
`subscribe_disconnected`, `subscribe_new_messages`, `subscribe_expunged` and `subscribe_alert` methods return a
move-only `subscription` object: its destructor or `reset()` removes only that callback. Use `subscribe_*` together
with `std::weak_ptr` in the lambda to tie the callback to the lifetime of the owner:
`[weak = weak_from_this()](const std::string& text) { if (auto self = weak.lock()) self->handle(text); }`.
A callback that is already running finishes; removing a subscription prevents the next calls.

### Reconnection

`reconnect(cb)` connects again, logs in with the arguments of the last successful `login` / `authenticate_*` (the
connection keeps them, the password or the token included, in memory) and selects (or examines) the folder that was
selected. The folder objects stay valid. The commands that were waiting for an answer when the connection broke have
got an error (`operation_aborted` and the like); they are **not** sent again, since a command that changes something may
have been carried out already.

`auto_reconnect(true, cb)` does the same by itself when the connection is lost (an error of the network, a `BYE` of the
server): attempts after 1, 2, 4, 8, 16 and 30 seconds; `cb` gets the result, the error of the last attempt if all have
failed. Until then commands are refused with `not_connected` / `not_logged_in`. `disconnect()` and `logout` do not start
it. An OAuth token that has expired makes the login of the reconnection fail: call `authenticate_oauth` again.

### Texts in UTF-8

* **Names of folders** are UTF-8 for the user, in the commands and in the answers. The connection sends them in the
  modified UTF-7 of RFC 3501 (for example, `[Gmail]/&BB4EQgQ,BEAEMAQyBDsENQQ9BD0ESwQ1-` is the encoded form of a localized folder name) and decodes
  the answers, until the server has enabled `UTF8=ACCEPT` or `IMAP4rev2` (`ENABLE`) or knows IMAP4rev2 only; then
  UTF-8 goes as it is. The patterns of `list` / `lsub` are encoded too.
* **The subject and the names of the addresses** of a `message` are decoded (RFC 2047 encoded words, any character set
  iconv knows: koi8-r, windows-1251, ISO-8859-x, GB2312 ...).
* **Attachments**: the name is `filename` of Content-Disposition (RFC 2231: `filename*=utf-8''...`, also in pieces),
  else `name` of Content-Type (RFC 2231 or encoded words). `disposition` is `attachment`, `inline` or empty;
  `content_id` is without `<>`; `is_inline()` tells a picture of the HTML text (`cid:`) from a file. A text part is a
  file only if it has a name or is an `attachment`.
* **`found`** keeps ranges: `ALL 1:1000000` of ESEARCH is one range; `message_set::uids(*found)` takes the ranges as
  they are.

### Session states and command classes

```
command                  any state                    capability, noop, logout, id
 +- command_connected    before login                 login, authenticate_*
 +- command_authenticated  after login                select, examine, create, list, status, ...
     +- command_selected   needs a folder object      search, fetch, store, copy, move, expunge, check, sort, thread, close, unselect
         +- command_unselect                          unselect
```

Folder commands take the `std::shared_ptr<objects::folder>` that `select`/`examine` returned, not a name.

### Automatic folder switching

Only one folder is selected on the server. When a command is given for a folder that is not the current one, the
connection **selects it first**, then runs the command, transparently to the user. `unselect` of a folder that is not
selected does nothing. `close` makes the folder object invalid (`folder::invalid()`), every later command on it fails
with `errc::folder_closed`. `unselect` does not invalidate the folder; the next command selects it again.
A failed `select` leaves the session without a selected folder.

## 4. Callbacks (`callbacks.h`)

```cpp
using status_lambda_t = std::function<void(const error_code&, const std::string& message)>;
using object_lambda_t = std::function<void(const error_code&, const std::string& message, const std::shared_ptr<object>&)>;
using json_lambda_t   = std::function<void(const error_code&, const std::string& message, json::object)>;
using callback_t      = std::variant<status_lambda_t, json_lambda_t, object_lambda_t>;   // command.h
```

* `error_code` is `boost::system::error_code`; an empty one means success.
* `message` is the text of the server (for the user as it is). `error_code::message()` describes the *kind* of error.
* `status_lambda_t`: the result only. `object_lambda_t`: the object that the command produced (may be `nullptr` for commands
  without an answer object); cast it by `object::type()` or `dynamic_pointer_cast`. `json_lambda_t`: the same object as JSON
  (`object::as_json()`).
* Callbacks run on the `io_context` thread that handles the connection. Commands with no interesting result have a default
  `status_lambda_t(nullptr)` callback (the result is ignored).

## 5. Errors (`errors.h`)

`imap::error_code` with its own category `imap` and `enum class errc`. Texts are static English sentences.

| Group | Values |
|---|---|
| Server answer | `no`, `bad` (no known code), `protocol_error` (unparsable answer) |
| Session state | `not_connected`, `not_logged_in`, `already_logged_in`, `not_selected`, `folder_closed`, `invalid_argument`, `encryption_required`, `starttls_unsupported`, `tls_already_active`, `auth_method_unsupported`, `capability_missing`, `login_disabled` |
| Response codes | `alert`, `already_exists`, `authentication_failed`, `authorization_failed`, `nonexistent`, `over_quota`, `no_perm`, `temp_fail`, `too_big`, `unavailable`, `use_attr`, ... (the IANA registry of IMAP response codes: `[CODE]` of a `NO`/`BAD`/`BYE` line is mapped to the matching value) |

Network errors and time-outs are plain Boost errors (`boost::asio::error::timed_out`, `operation_aborted`,
`host_not_found`, ...). Compare with `ec == imap::errc::already_logged_in`.
`timeout` is returned when the overall command time-out (`connection::command_timeout`) expires.

`invalid_argument` is returned **before** anything is sent when an argument cannot be sent (a folder name with a line
break, an empty or mixed `message_set`, an empty flag list, an invalid search text).

## 6. Domain API (`domain.h`)

The primary user-facing layer. Raw IMAP commands (`command::*`), `fetch_item/fetch_section`, `search::ret`,
`list::opt`, `status_item`, `numbering::sequence`, `convert_item` and annotation entries stay in the raw/advanced
layer. The Domain API (`imap::domain`) wraps them:

| Function | What it does |
|---|---|
| `create_connection(io, host, port, connection_options)` | Creates a connection with the timeout and protocol handshake options. |
| `connect(conn, user, secret, cb)` | Connects, does STARTTLS when configured, chooses the strongest offered SASL mechanism and enables UTF8=ACCEPT/QRESYNC. |
| `server_info(conn, [server_id], cb)` | Sends the ID fields of the client (defaults or custom `domain::server_id`) and returns `domain::server_details` (name, version, vendor, fields). |
| `open_folder(conn, folder, read_only, cb)` | Selects (or examines) a folder and returns `objects::folder`; use it before `search`/`fetch_*`. |
| `create_folder`, `remove_folder`, `rename_folder`, `subscribe_folder`, `unsubscribe_folder` | Folder management without CREATE/DELETE/RENAME/SUBSCRIBE names. |
| `list_folders(conn, [options], cb)` | Folder tree; automatically requests LIST-STATUS/CHILDREN/SPECIAL-USE/MYRIGHTS/METADATA where available. |
| `list_children(conn, node, cb)`, `list_subscribed(conn, cb)`, `find_folder(root, name)`, `special_folder(root, purpose)` | Folder navigation without LIST patterns or LSUB. |
| `refresh_status(conn, folder, cb)` | Folder status as `domain::folder_state` (`messages`, `unseen`, `recent`, `uid_next`, `uid_validity`, `highest_mod_seq`, `mailbox_id`). |
| `get_sync_state(folder)` / `sync(conn, folder, state, cb)` / `sync_changes` | `sync_state` (UIDVALIDITY, HIGHESTMODSEQ, UIDNEXT, known UIDs) and `sync_result` with new/changed UIDs and `removed` VANISHED ranges; QRESYNC is used when available. |
| `message_ref::uid/all/from/found/from_uids` | UID-only set of messages for the Domain API. |
| `search(folder, search_query, cb)` | Search/page; the library chooses ESEARCH/PARTIAL and returns `search_result` with UIDs/COUNT/MIN/MAX. |
| `fetch_summary`, `fetch_messages`, `fetch_headers`, `fetch_attachment`, `fetch_text` | Return `domain::message_info` (number, uid, subject, addresses, flags, attachments, parsed `mail::message` content) without sections/BODY[]. |
| `upload_message`, `upload_parts`, `set_note`/`get_notes`, `set_folder_note`/`get_folder_note` | APPEND/CATENATE/ANNOTATE/METADATA as domain operations. |
| `set_flags`, `set_keywords`, `copy_messages`, `move_messages`, `delete_messages`, `expunge_folder`, `expunge_messages` | Message changes without STORE/COPY/MOVE/EXPUNGE syntax; `delete_messages` marks `\Deleted`, `expunge_*` removes it. |
| `logout`, `reconnect`, `auto_reconnect` | Connection control without LOGOUT/state details. |
| `grant`/`revoke` with `permission`, `account_limits` → `limit_info` | ACL and quota without rights letters/quota kinds. |
| `sort(folder, sort_query, cb)`, `thread(folder, criteria, cb)`, `reset_collation(conn, cb)` | Sorting/conversations/collation without SORT/THREAD algorithm names. |
| `notify(conn, notify_options, callback)` / `notification_event` / `notify_handle` | NOTIFY (RFC 5465): server push subscriptions for selected/other folders; maps events to domain `notification_event`, disables auto-IDLE while active and restores it on stop; RAII `notify_handle` sends `NOTIFY NONE`. |
| `classify(ec)` | Domain category of an error (`connection`, `authentication`, `access`, `not_found`, `timeout`, `refused`, `server`, `invalid_argument`). |

### 6.1 Async and sync names

The callback-based Domain API has the explicit alias `ashprenger::mail::imap::async_domain` (the old name
`imap::domain` stays as an alias). The blocking wrapper is in `ashprenger::mail::imap::sync_domain`
(`include/ashprenger/mail/imap/sync_domain.h`, included by `imap.h`). It owns an `asio::io_context` and a worker
thread and reuses the asynchronous Domain API internally:

```cpp
imap::sync_domain::connection c("imap.example.com", std::nullopt, {});
c.connect("user@example.com", "password");
const auto root = c.list_folders();
const auto state = c.refresh_status("INBOX");
const auto inbox = c.open_folder("INBOX");
const auto found = c.search(inbox, {.criteria = imap::search_criteria::all()});
const auto messages = c.fetch_summary(inbox, imap::domain::message_ref::uid(found.uids.front()));
```

- `sync_domain::connection` methods block and return values; failures throw `std::system_error` (the original
  `imap::error_code` is preserved). Concurrent calls on one connection are serialized by an internal mutex.
- Destructor is safe: it serializes `disconnect()` on the worker thread, then stops the worker and joins it. Do not
  call sync methods from the worker thread itself (they wait for it); ordinary threads are fine.
- Long-lived event subscriptions (`notify`) return a `sync_domain::notify_handle` that keeps the wrapper's
  `io_context` alive until `reset()`/destruction; events keep the callback interface and run on the worker thread.
- `server_info(server_id)` accepts custom ID fields (`name`, `version`, `vendor`, `support_url`, `address`).
- Calling a synchronous method from the worker thread throws `errc::invalid_argument` instead of hanging.
- The destructor resets active `notify_handle`s and waits for a `NOOP` before disconnecting, so `NOTIFY NONE` is sent while the connection is alive.
- Sync methods mirror the Domain API: folder management, flags/keywords, copy/move/delete/expunge, `logout`, `reconnect`, `auto_reconnect`.
- The raw layer (`imap::command::*`) remains unchanged and is still the Advanced API.

## 7. Raw commands (Advanced API)

`conn` is a `std::shared_ptr<connection>`, `folder` a `std::shared_ptr<objects::folder>`, `cb` a `callback_t`.

### Any state

| Function | Object | Notes |
|---|---|---|
| `capability(conn, cb)` | `objects::capability` | |
| `noop(conn, cb)` | - | Also receives pending updates. |
| `logout(conn, cb)` | - | |
| `id(conn, cb)`, `id(conn, {{id_field, text}...}, cb)` | `id` | RFC 2971. Fields are enums. |
| `notify(conn, notify_options, cb)`, `notify_none(conn, cb)` | - | Raw NOTIFY SET/NONE (RFC 5465). Untagged responses are delivered to `connection::on_untagged()` / `subscribe_untagged()` as `untagged_event` (`status`, `fetch`, `exists`, `expunge`, `list`, `vanished`, `bye`). |

### Before login

| Function | Notes |
|---|---|
| `login(conn, name, password, cb)` | `already_logged_in` if authenticated. |
| `compress(conn, "DEFLATE", cb)` | COMPRESS=DEFLATE (RFC 4978): switches both directions to raw DEFLATE; requires `COMPRESS=DEFLATE`; `compression_active` if already compressed. |
| `language(conn, {ranges...}, cb)` / `language(conn, cb)` | LANGUAGE (RFC 5255): selects the language of human-readable answers or asks for the available languages (`languages` object: `tags()`, `active()`, `available()`). Requires `LANGUAGE`. |
| `conversions(conn, source, target, cb)` | CONVERT (RFC 5259): available conversions (`conversions` object, `conversion_info`). |
| `convert(folder, message_set, conversion_parameters, {convert_item...}, cb, numbering = uid)` | CONVERT/UID CONVERT (RFC 5259): converted `BINARY`, `BINARY.SIZE`, `BODYPARTSTRUCTURE`, `AVAILABLECONVERSIONS`, `BODY[HEADER]`/`MIME`; returns `converted` (`converted_message`, `converted_value`). Requires `CONVERT` and `BINARY`. |
| `starttls(conn, cb)` | STARTTLS: switches a `security::starttls` connection to TLS, discards the capabilities and asks `CAPABILITY` again; `encryption_required`, `starttls_unsupported`, `tls_already_active`. |
| `authenticate(conn, auth_method, name, secret, cb)` | SASL: `plain`, `login`, `oauth` (XOAUTH2), `oauthbearer`, `scram_sha256`, `cram_md5`. Uses the initial response with `SASL-IR`, otherwise answers the server continuations. |
| `authenticate_plain(conn, name, password, cb)` | The same as `authenticate(..., auth_method::plain, ...)`. |
| `authenticate_oauth(conn, name, token, cb)` | The same as `authenticate(..., auth_method::oauth, ...)` (XOAUTH2; an error challenge is answered with the empty line). |

### Authenticated

| Function | Object | Notes |
|---|---|---|
| `enable(conn, name \| names, cb)` | `enabled` | e.g. `UTF8=ACCEPT`. |
| `select(conn, folder, cb)`, `examine(...)` | `objects::folder` | `examine` is read-only. The overload with `select_parameters` sends `(CONDSTORE)`, `(ANNOTATE)` or `(QRESYNC (uidvalidity modseq [known-uids [(sequence-set uid-set)]]))` (RFC 7162/5257). |
| `append(conn, folder, mail, [flags, keywords, date], cb)` | `uidplus` | Puts a `mail::message` into the folder; optional flags/keywords/internal date. `uidplus` carries `APPENDUID`. |
| `append(conn, folder, {catenate_part...}, [flags, keywords, date], cb)` | `uidplus` | CATENATE (RFC 4469): the server assembles the message from `TEXT` literals and `URL` parts. Requires `CATENATE`. |
| `append(conn, folder, {append_item...}, cb)` | `uidplus` | MULTIAPPEND (RFC 3502): several messages with their own flags/keywords/dates; `APPENDUID` has a UID set. Requires `MULTIAPPEND`. |
| `create(conn, folder, cb)`, `create(conn, folder, {purpose_t...}, cb)`, `create(conn, parent, name, cb)`, `remove(conn, folder, cb)`, `rename(conn, folder, new_name, cb)` | - | `remove` is IMAP DELETE. The second `create` appends `name` to `parent` (`folder_ref::child`): `create(conn, *node, "2024", cb)` creates `parent/2024`. The overload with `purpose_t` sends CREATE-SPECIAL-USE `(USE (\Sent ...))` (RFC 6154). |
| `subscribe`, `unsubscribe` | - | |
| `list(conn, pattern, [options], [returns], cb)` | `folder_node` (the root) | Patterns `*`, `%`; options/returns from `list::opt`, `list::ret`. The answer is the root of the tree (`is_root()`), its children are the top-level folders. |
| `list(conn, pattern, opts, rets, status_items, cb)` | `folder_node` (the root) | LIST-STATUS (RFC 5819): `RETURN (STATUS (items...))`; each matched folder has `folder_node::status()` (a `folder_status`). |
| `list(conn, pattern, opts, rets, status_items, metadata_entries, cb)` | `folder_node` (the root) | LIST-EXTENDED (RFC 5258): `RETURN (METADATA (entries...))`; `folder_node::rights()` (`my_rights`) and `metadata()` (`metadata`) are attached from `MYRIGHTS`/`METADATA` responses. |
| `lsub(conn, pattern, cb)` | `folder_node` (the root) | RFC 3501 only. |
| `status(conn, folder_name, {status_item...}, cb)` | `folder_status` | |
| `namespaces(conn, cb)` | `namespaces` | |
| `get_quota(conn, root, cb)`, `get_quota_of_folder(conn, folder, cb)`, `set_quota(conn, root, {{quota_kind, n}...}, cb)` | `quota` | RFC 2087. |
| `get_acl`, `my_rights`, `set_acl(conn, folder, account, store_mode, rights_t, cb)`, `delete_acl`, `listrights(conn, folder, account, cb)` | `acl`, `my_rights`, `list_rights` | RFC 4314; `list_rights` has `required()` and `groups()`. |
| `comparator(conn, [orders...], cb)` | `comparator` | RFC 5255, I18NLEVEL=2: `active()` and matching `available()`. |
| `get_metadata(conn, folder, {entries}, cb)`, `set_metadata(conn, folder, entry, optional<value>, cb)` | `metadata` | RFC 5464; no value removes the entry. |

### With a selected folder

| Function | Object | Notes |
|---|---|---|
| `search(folder, search_criteria, cb, numbering = uid)` | `found` | UIDs (default) or numbers. |
| `search(folder, criteria, returns, cb, numbering, partial)` | `found` | ESEARCH (RFC 4731): `search::ret::{min,max,all,count,save,partial,context,update}`; `SAVE` + `search_criteria::saved()` (`$`) for SEARCHRES; `PARTIAL first:last` (RFC 9394) fills `found::partials()`. `CONTEXT`/`UPDATE` need `CONTEXT=SEARCH`. The result has `tag()`, `is_uid()`, `min()`, `max()`, `count()`. |
| `search(folder, search_options, cb)` | `found` | `search_options{criteria, returns, by, partial}`. |
| `cancelupdate(folder, tag, cb)` | - | CONTEXT=SEARCH (RFC 5267): cancels the contextual search with the tag (`NOUPDATE` gives `no_update`). |
| `fetch(folder, message_set, {fetch_item...}, cb)` | `messages` | Header data, flags, `structure`, `body` (the whole raw MIME message), `modseq` (CONDSTORE), `savedate` (RFC 8514), `emailid`/`threadid` (OBJECTID), `preview` (RFC 8970), `snippet`. Empty list = all metadata items. |
| `fetch(folder, message_set, fetch_options, cb)` | `messages` | `fetch_options{items, sections, annotation, modifiers}`; `modifiers.changed_since` sends `(CHANGEDSINCE n)` (RFC 7162). |
| `fetch(folder, message_set, items, {fetch_section...}, cb)` | `messages` | Full FETCH sections: `BODY.PEEK[BODY\|HEADER\|TEXT\|MIME\|HEADER.FIELDS(...)\|1.2]`, partial `<origin.count>`, `BINARY.PEEK`/`BINARY`/`BINARY.SIZE`. Data in `imap::message::sections()` (`fetched_section`); whole body or full HEADER+TEXT is parsed into `content()`. |
| `fetch(folder, message_set, items, sections, annotation_request, cb)` | `messages` | ANNOTATE (RFC 5257): `ANNOTATION (entries) (attributes)`; data in `message::annotations()`. Requires `ANNOTATE-EXPERIMENT-1`. |
| `store_annotations(folder, message_set, {annotation_entry...}, cb)` | - | STORE ... ANNOTATION (entry (attribute value ...)); a missing value removes the attribute. Requires `ANNOTATE-EXPERIMENT-1`. |
| `sort(folder, {sort_by...}, criteria, cb, numbering)` | `found` | Needs `SORT`; `sort_key::{arrival, cc, date, from, size, subject, to, display, display_to, annotation}`; `display`/`display_to` need `SORT=DISPLAY`, `annotation` needs `ANNOTATE-EXPERIMENT-1`. |
| `sort(folder, order, criteria, returns, cb, numbering)` | `found` | ESORT (RFC 5267): `RETURN (MIN MAX ALL COUNT)` in `found`. |
| `sort(folder, sort_options, cb)` | `found` | `sort_options{order, criteria, returns, by}`. |
| `thread(folder, thread_algorithm, criteria, cb, numbering)` | `threads` | Needs `THREAD=...`. |
| `convert`, `conversions` | `converted`, `conversions` | CONVERT (RFC 5259). |
| `store(folder, message_set, store_mode, {flag...}, {keywords}, cb)` | - | `add`, `remove`, `replace`; the flag list must not be empty. |
| `store(folder, message_set, store_options, cb)` | - | `store_options{mode, flags, keywords, unchanged_since}`; `unchanged_since` sends `UNCHANGEDSINCE` and `MODIFIED` gives `errc::modified`. |
| `store_annotations(folder, message_set, {annotation_entry...}, cb)` | - | STORE ... ANNOTATION (RFC 5257). |
| `copy`, `move(folder, message_set, destination_name, cb)` | `uidplus` | `move` needs `MOVE` (rev2 or extension); `uidplus` carries `COPYUID` (source and destination UIDs). |
| `expunge(folder, cb)`, `expunge(folder, message_set, cb)` | - | The second form is UID EXPUNGE (needs UIDs and `UIDPLUS`). |
| `check(folder, cb)` | - | |
| `close(folder, cb)` | - | Expunges deleted messages, invalidates the folder object. |
| `unselect(folder, cb)` | - | Does not expunge, does not invalidate. |

**Implemented extensions:** CONDSTORE/QRESYNC, LISTRIGHTS, COMPARATOR, ANNOTATE, CONVERT, COMPRESS=DEFLATE, LANGUAGE, UIDPLUS, CATENATE, MULTIAPPEND, LIST-EXTENDED, LIST-STATUS, SORT=DISPLAY, ESORT, CONTEXT=SEARCH, WITHIN, SAVEDATE, OBJECTID, PREVIEW, SNIPPET, URL-PARTIAL, SCRAM-SHA-256-PLUS.

**Not implemented:** IDLE and NOTIFY.

## 8. Objects

All derive from `imap::object` (`object.h`): `type()` returns `object::object_t`, `as_json()` the JSON form. Container-like
objects also derive from the System wrappers, so they can be iterated and indexed directly.

| Class (header) | `type()` | Is also | Content | JSON |
|---|---|---|---|---|
| `objects::capability` (`object_capability.h`) | `t_capability` | `vector<string>` | `standard()` (e.g. `IMAP4rev1`), `has(name)`, `value("AUTH")` | `{"CAPABILITY": {"standard", "items", "values"}}` |
| `enabled` | `t_enabled` | `vector<string>` | extensions enabled | `{"ENABLED": [...]}` |
| `id` | `t_id` | `unordered_map<string,string>` | `value(id_field)`, `value(name)` | `{"ID": {...}}` |
| `folder_node` | `t_folder_node` | `vector<shared_ptr<folder_node>>` (subfolders; the root has the top-level folders) | `status()` (LIST-STATUS), `name()` / `str()` / `operator std::string` (full path, e.g. `Archive/2024`), `parent()`, `depth()`, `synthetic()` (the node is made for a parent that LIST has not returned), `is_root()` (the root returned by LIST / LSUB), `selectable()`, `exists()`, `has_children()`, `can_have_children()`, `subscribed()`, `marked()`, `remote()`, `contains(attribute_t)`, `attributes()`, `purpose()`, `separator()`, `mailbox()`, `old_name()` | `{"LIST": {...}, "FOLDERS": [...]}` |
| `folder_status` | `t_folder_status` | `unordered_map<status_item,uint64_t>` | `path()` / `operator std::string`, `value(status_item)`, `mailbox_id()` | `{"STATUS": {...}}` |
| `namespaces` | `t_namespaces` | | `personal()`, `other_users()`, `shared()` (`namespace_info{prefix, delimiter}`) | `{"NAMESPACE": {...}}` |
| `objects::folder` | `t_folder` | | see below | |
| `found` | `t_found` | ranges of numbers, walked one by one | numbers or UIDs: `size()`, `begin()/end()`, `[i]`, `front()`, `back()`, `contains(n)`, `ranges()`; ESEARCH: `tag()`, `is_uid()`, `min()`, `max()`, `count()`, `partials()` | `{"FOUND": [...], "TAG", "UID", "MIN", "MAX", "COUNT", "PARTIAL"}` |
| `messages` | `t_messages` | `vector<shared_ptr<message>>` | | `{"MESSAGES": [...]}` |
| `message` | `t_message` | | `number()`, `uid()`, `size()`, `internal_date()`, `has_flag()`, `has_keyword()`, `subject()`, `date()`, `message_id()`, `in_reply_to()`, `from()/to()/cc()/bcc()/reply_to()` (`mail_address{name,email}`), `attachments()` (`attachment{part, filename, type, size, disposition, content_id}`, `is_inline()`), `modseq()`, `body()` (raw MIME), `sections()` (`fetched_section{section, binary, size_only, origin, size, data}`), `annotations()` (`annotation_entry{name, attributes}`), `content()` (`mail::message` parsed from the whole body or HEADER+TEXT: decoded text/html/attachments) | `{"MESSAGE": {...}}` |
| `threads` | `t_threads` | `vector<thread_item>` | `thread_item{optional number, replies}` | `{"THREADS": [...]}` |
| `quota` | `t_quota` | `vector<quota_item>` | `quota_item{kind, usage, limit}` | `{"QUOTA": [...]}` |
| `languages` (`object_language.h`) | `t_languages` | - | `tags()`, `active()` (one-tag switch response), `available()` (list response), `size()`, `empty()` | `{"LANGUAGE": [...]}` |
| `conversions` (`object_convert.h`) | `t_conversions` | `vector<conversion_info>` | `source_type`, `target_type`, `parameters` | `{"CONVERSIONS": [...]}` |
| `converted` (`object_convert.h`) | `t_converted` | | `messages()` (`converted_message{number, uid, values}`), `converted_value{item, size, data, types, error}` | `{"CONVERTED": [...]}` |
| `uidplus` (`object_uidplus.h`) | `t_uidplus` | | `uid_validity()`, `appended_uids()`, `appended_uid()`, `source_uids()`, `destination_uids()` | `{"UIDPLUS": {...}}` |
| `acl` | `t_acl` | `unordered_map<string, rights_t>` | account -> rights | `{"ACL": {"anna": "lrswi"}}` |
| `my_rights` | `t_my_rights` | `unordered_set<right>` | | `{"MYRIGHTS": "lrswi"}` |
| `metadata` | `t_metadata` | `unordered_map<string,string>` | `value(entry)` | `{"METADATA": {...}}` |
| `flags` | `t_flags`, `t_permanent_flags` | `unordered_set<flag_t>` | `keywords()`, `contains_keyword()` | `{"FLAGS": {...}}` |

Objects are immutable results except `objects::folder`, which is kept up to date by the connection.

**Folders in commands.** Every command that takes a folder name takes a `folder_ref` (`folder_path.h`): a string with
the full UTF-8 name, a `folder_node` node of the tree (or a `shared_ptr` to it), the root that LIST returns, or a
`folder_status` / `objects::folder`. The full path of a node is used, so a folder of any depth can be passed directly:
`command::select(conn, *node, cb)`. A relative name is appended with `child()` or `/`: `*node / "Archive"` gives
`Archive/...`; `*root / "Archive"` gives the top-level folder `Archive`. Children of `folder_node` are iterated
directly (`for (auto& child : *node)`), and `parent()` goes up the tree.
Their constructors are private: only the library creates them (`detail::access`).

### `objects::folder`

The handle of an opened folder and the argument of every folder command.

```cpp
path()                  read_only()              invalid()
exist()   recent()   unseen()   uid_next()   uid_validity()   highest_mod_seq()
flags()   permanent_flags()      // keyword lists the server announced
```

The counters follow the server: `EXISTS` sets the count, `EXPUNGE` and `VANISHED` decrease it, unsolicited updates (also while
other commands run) are applied. The values are atomic; `flags()` copies under a lock. After `close` the object is
`invalid()` forever; a new `select`/`examine` returns a new object. Compare `uid_validity()` between sessions to know
whether cached UIDs are still valid.

## 8. Request builders

### `message_set` (`message_set.h`)

Which messages a command works with. UIDs and numbers cannot be mixed.

```cpp
message_set::uid(5) | message_set::uid_range(10, 20)
message_set::all_uids()            message_set::sequence(3)           message_set::sequence_range(1, 9)
message_set::all_sequence()        message_set::uids(*found)          // any container of numbers
set.by() -> numbering              set.valid()     set.str() -> "5,10:20"
```

An empty or mixed set is `invalid` and the command fails with `errc::invalid_argument`. The value of a UID or a
sequence number is a 32-bit `nz-number` (`1..4294967295`); a bigger value or a reversed range makes the set invalid.

**Prefer UIDs.** Sequence numbers are positions of the messages in the folder: when a command is waiting in the queue
and an `EXPUNGE` happens before it is sent, the same numbers may point to other messages. `fetch`, `store`, `copy`,
`move`, `store_annotations` and `convert` accept `message_set::sequence(...)` / `numbering::sequence`, but log a warning
at `log_level::warning`; use `message_set::uid(...)` / `numbering::uid` (the default for `search`, `sort` and `thread`)
unless the protocol itself requires sequence numbers.

`uids(container)` sorts the numbers and joins the neighbours into ranges (`1 2 3 7` -> `1:3,7`). A set whose text is
longer than 4000 bytes is sent in several commands, one after another (the servers limit the line of a command, Gmail
to about 8 KB): `fetch`, `store`, `copy`, `move` and UID `expunge` do that. The callback is called once; `fetch` gives
the messages of all the parts in one `messages` object; an error stops the rest of the parts (the parts before it have
been carried out).

### `search_criteria` (`search_criteria.h`)

Typed builder; the protocol syntax and quoting are produced by the library.

```cpp
using sc = imap::search_criteria;
auto c = sc::without_flag(imap::flag::seen) && (sc::from("anna") || sc::subject("report")) && !sc::larger(1'000'000);
```

`all`, `with_flag`, `without_flag`, `with_keyword`, `without_keyword`, `from`, `to`, `cc`, `bcc`, `subject`, `body`, `text`,
`header(field, text)`, `received_before/on/since(year_month_day)`, `sent_before/on/since`, `larger`, `smaller`,
`uid_range(first, last)`, operators `&&`, `||`, `!`. Texts with a line break make the criteria `valid() == false`.

## 9. Vocabulary (`core.h`)

User-facing enums only: `attribute::attribute_t`, `purpose_t`, `id_field`, `status_item`, `numbering {sequence, uid}`,
`right` (+ `rights_t` in `acl_rights.h`), `store_mode {add, remove, replace}`, `fetch_item {flags, envelope, size,
internal_date, structure}`, `quota_kind`, `sort_key` / `sort_by{key, descending}`, `thread_algorithm
{ordered_subject, references}`, `flag::flag_t {seen, answered, flagged, deleted, draft, recent, new_allowed}`,
`list::opt::opt_t`, `list::ret::ret_t`, `status::status_t {ok, no, bad, preauth, bye}`.
Protocol names of these items are in `keywords.h`.

## 10. The parser (`lexis.h`) - for library developers

`lexis::line_builder` builds a tree of `node` (`t_atom, t_string, t_list, t_code, t_offset, t_nil, t_number`) in one pass
over the characters (including literals). `lexis::parse(line)` looks the first keyword up in a table of `rule`s and returns
`optional<parsed>`: `type` (`response_type`) and `args` (`value_t` variants) with typed access
`get_if<T>(arg_t, nth)` / `get<T>`. Structures: `text_code`, `status_att`, `list_extension`, `namespace_entry`,
`quota_resource`, `name_value`, `thread_node`, `address`, `envelope`, `body_part`, `msg_att`, `uid_range`,
`search_return_item`. An unknown or malformed line yields an empty result and is ignored. To support a new response add a
`response_type`, a rule, and an object that is built from `parsed` (`detail::access::create_object`).

### Adding a command

1. Declare a static function in the public `command` (`include/.../imap/command.h`) and define it in the matching
   `src/imap/command_*.cpp` (the text is built from quoted arguments: `lexis::quote`, `request::quote`).
2. Choose the base by state (`request_authenticated`, `request_selected`, ...) through `request::process_command<T>(...)`.
3. Give the `object::object_t` to return and, if needed, a new public object class: data, getters and `as_json()` in
   `include`, a private constructor and `friend struct detail::access;`. Its builder `access::make_xxx(parsed | data)`
   goes to the matching `src/imap/objects_*.cpp`.
4. Add the builder to `access::create_object` and the source to `CMakeLists.txt`.

## 11. Live test

`tests/live_main.cpp` runs `run_live_test()` (`tests/live_test.cpp`) against the account taken from environment variables. It checks every command above
over a real connection, changes nothing in the mail (works on a copy of one message in two temporary folders that are
deleted at the end) and prints `PASS`/`FAIL`/`SKIP` with a summary; the exit code is 1 if a test failed.

```
./cmake-build-debug/mail            # all tests
./cmake-build-debug/mail fetch      # tests whose name contains "fetch" (connect, login and capability always run)
```

Tests for extensions the server does not announce (`ACL`, `METADATA`, `SORT`, `THREAD`, `UIDPLUS`, ...) are skipped. The login and the password of the test account are read from the environment variables described in README.

### Without an account

* `tests/tools/run_imap_local.sh build/mail` starts `tests/tools/fake_imap_server.py` (TLS on port 2993, the folders in
  memory, every extension the client uses) and runs the same test with `mail imap-local`. Its folders `fake-drop`,
  `fake-bye`, `fake-new-message`, `fake-expunge`, `fake-no-code` and `fake-bad` make the server break the connection,
  say BYE, send an unexpected update or an error; the tests `local: ...` use them for the updates, the errors, the
  reconnection and a long set of messages (the server refuses a line longer than 8000 bytes). Used by CI.
* `lexis_test` (CTest `imap_lexis`): the lexer on recorded answers - the examples of RFC 3501 / 9051, literals (1 MB,
  with parentheses and CRLF inside, several in a line), nested parentheses, UTF-8, empty lists, NIL, the parsed FETCH
  (ENVELOPE, BODYSTRUCTURE, sections) and the forms of the other answers, the quoting and the literals of the commands.

## 12. Known limitations

* IDLE and NOTIFY are not implemented.
* The certificate is verified by `tcp_stream` when `verify_certificate` is true (the default); `false` is only for
  development and tests.
* A command time-out is overall (from queueing to the answer) and configurable via `connection::command_timeout`;
  after it expires the connection is closed, so the command and the queued commands get `errc::timeout`.
* FETCH data of unsolicited updates is not applied to the folder counters.

---

Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
