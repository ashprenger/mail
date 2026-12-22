# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
from fake_imap_common import *


class CoreMixin:
    def __init__(self, sock):
        self.sock = sock
        self.buf = b""
        self.authenticated = False
        self.selected = None            # the Folder
        self.read_only = False
        self.pending = []               # the untagged updates for the selected folder
        self.closed = False
        self.utf8 = False               # ENABLE UTF8=ACCEPT: the names go in UTF-8
        self.saved = []                 # the saved result of SEARCH RETURN (SAVE) (SEARCHRES)
        self.saved_uid = False
        self.compressed = False
        self.compressor = None
        self.decompressor = None
        self.language = "EN"
        self.notify_config = None

    def inname(self, token):
        name = text_of(token)
        if name is None or self.utf8:
            return name
        if any(ord(c) > 127 for c in name):
            raise ValueError("8-bit name without UTF8=ACCEPT")
        return mutf7_decode(name)

    def outname(self, name):
        return quote(name if self.utf8 else mutf7_encode(name))

    def send(self, text):
        data = (text + "\r\n").encode()
        if self.compressed:
            data = self.compressor.compress(data) + self.compressor.flush(zlib.Z_SYNC_FLUSH)
        self.sock.sendall(data)

    def fill(self):
        data = self.sock.recv(65536)
        if not data:
            return False
        if self.compressed:
            self.buf += self.decompressor.decompress(data)
        else:
            self.buf += data
        return True

    def read_line(self):
        while b"\r\n" not in self.buf:
            if not self.fill():
                return None
        line, self.buf = self.buf.split(b"\r\n", 1)
        return line

    def read_bytes(self, size):
        while len(self.buf) < size:
            if not self.fill():
                return None
        data, self.buf = self.buf[:size], self.buf[size:]
        return data

    def read_command(self):
        """The line of a command with its literals: the literals are replaced by \\0N\\0, see tokenize"""
        literals = []
        text = b""
        while True:
            line = self.read_line()
            if line is None:
                return None, []
            m = re.search(rb"\{(\d+)(\+?)\}$", line)
            if not m:
                text += line
                break
            text += line[:m.start()] + b"\0" + str(len(literals)).encode() + b"\0"
            if not m.group(2):
                self.send("+ Ready")
            data = self.read_bytes(int(m.group(1)))
            if data is None:
                return None, []
            literals.append(data.decode(errors="replace"))
        return text, literals

    def run(self):
        self.send("* OK [CAPABILITY %s] fake IMAP server ready" % CAPABILITIES)
        try:
            while not self.closed:
                text, literals = self.read_command()
                if text is None:
                    break
                if len(text) > MAX_LINE:
                    tag = text.split(b" ", 1)[0].decode(errors="replace")
                    self.send(f"{tag} BAD Line too long")
                    continue
                literals_of_thread.value = literals
                line = text.decode(errors="replace")
                parts = line.split(" ", 2)
                if len(parts) < 2:
                    self.send("* BAD Invalid command")
                    continue
                tag, name = parts[0], parts[1].upper()
                rest = parts[2] if len(parts) > 2 else ""
                if name == "UID":
                    sub = rest.split(" ", 1)
                    name = "UID " + sub[0].upper()
                    rest = sub[1] if len(sub) > 1 else ""
                try:
                    with lock:
                        self.dispatch(tag, name, rest)
                except Drop:
                    break
                except (ValueError, IndexError, KeyError) as e:
                    self.send(f"{tag} BAD {e}")
        except (ConnectionError, ssl.SSLError, OSError):
            pass
        finally:
            with lock:
                if self in sessions:
                    sessions.remove(self)
            try:
                self.sock.close()
            except OSError:
                pass

    def flush_updates(self):
        for update in self.pending:
            self.send(update)
        self.pending = []

    # ---------------------------------------------------------- the commands

    def dispatch(self, tag, name, rest):
        args = tokenize(rest)
        for token in args:
            special = text_of(token) if not isinstance(token, list) else None
            if special and special.startswith("fake-") and self.trigger(tag, special):
                return
        handler = getattr(self, "cmd_" + name.replace(" ", "_").lower(), None)
        if handler is None:
            self.send(f"{tag} BAD Unknown command {name}")
            return
        if name not in ("CAPABILITY", "NOOP", "LOGOUT", "LOGIN", "AUTHENTICATE", "ID", "ENABLE") and not self.authenticated:
            self.send(f"{tag} NO Log in first")
            return
        handler(tag, args)

    def trigger(self, tag, name):
        inbox = folders["INBOX"]
        if name == "fake-drop":
            self.sock.shutdown(socket.SHUT_RDWR)
            raise Drop()
        if name == "fake-bye":
            self.send("* BYE The server is going away")
            self.sock.shutdown(socket.SHUT_RDWR)
            raise Drop()
        if name == "fake-new-message":
            inbox.add(Message(0, "A new message", "Dora <dora@example.com>", "It has just come."))
            self.notify(inbox, "* %d EXISTS" % len(inbox.messages))
            self.send(f"{tag} NO A new message has come")
            return True
        if name == "fake-expunge":
            if inbox.messages:
                number = len(inbox.messages)
                inbox.messages.pop()
                self.notify(inbox, "* %d EXPUNGE" % number)
            self.send(f"{tag} NO The last message has gone")
            return True
        if name == "fake-no-code":
            self.send(f"{tag} NO [TRYCREATE] The folder does not exist")
            return True
        if name == "fake-bad":
            self.send(f"{tag} BAD The server does not understand it")
            return True
        if name == "fake-alert":
            self.send("* OK [ALERT] This is an alert from the server")
            self.send(f"{tag} NO [ALERT] The server sent an alert")
            return True
        if name == "fake-notify-status":
            self.send('* STATUS "Archive" (MESSAGES 7 UIDNEXT 8 UIDVALIDITY 1007 UNSEEN 3)')
            self.send(f"{tag} NO notified")
            return True
        if name == "fake-notify-flag":
            self.send("* 1 FETCH (UID 1 FLAGS (\\Seen \\Flagged))")
            self.send(f"{tag} NO notified")
            return True
        if name == "fake-notify-expunge":
            self.send("* 2 EXPUNGE")
            self.send(f"{tag} NO notified")
            return True
        if name == "fake-notify-mailbox":
            self.send('* LIST (\\HasNoChildren) "/" "NewFolder"')
            self.send(f"{tag} NO notified")
            return True
        if name == "fake-long-line":
            self.send("* NO " + "x" * 70000)
            return True
        if name == "fake-big-literal":
            self.send("* 1 FETCH (BODY[] {67108865}")
            return True
        if name == "fake-hang":
            return True
        return False

    def notify(self, folder, update):
        """The update goes to this session at once and to the others when they send a command"""
        for session in sessions:
            if session.selected is folder:
                if session is self:
                    self.send(update)
                else:
                    session.pending.append(update)

    def ok(self, tag, name, code=""):
        self.flush_updates()
        self.send(f"{tag} OK {code + ' ' if code else ''}{name} completed")

    def cmd_capability(self, tag, args):
        self.send("* CAPABILITY " + CAPABILITIES)
        self.ok(tag, "CAPABILITY")

    def cmd_idle(self, tag, args):
        if not self.selected:
            self.send(f"{tag} BAD No folder is selected")
            return
        self.send("+ idling")
        while True:
            line = self.read_line()
            if line is None:
                return
            if line.strip().upper() == b"DONE":
                self.send(f"{tag} OK IDLE completed")
                return

    def cmd_notify(self, tag, args):
        if not args:
            self.send(f"{tag} BAD NOTIFY needs an argument")
            return
        action = text_of(args[0]).upper()
        if action == "NONE":
            self.notify_config = None
            self.ok(tag, "NOTIFY")
            return
        if action != "SET":
            self.send(f"{tag} BAD Unsupported NOTIFY form")
            return
        flat = []
        def collect(token):
            if isinstance(token, list):
                for item in token:
                    collect(item)
            else:
                value = text_of(token)
                if value:
                    flat.append(value.upper())
        for token in args[1:]:
            collect(token)
        if any("FAKE-NOTIFY-OVERFLOW" in item for item in flat):
            self.send(f"{tag} NO [NOTIFICATIONOVERFLOW] The subscription is too expensive")
            return
        self.notify_config = args[1:]
        self.ok(tag, "NOTIFY")

    def cmd_noop(self, tag, args):
        self.ok(tag, "NOOP")

    def cmd_check(self, tag, args):
        if not self.need_selected(tag):
            return
        self.ok(tag, "CHECK")

    def cmd_logout(self, tag, args):
        self.send("* BYE Logging out")
        self.send(f"{tag} OK LOGOUT completed")
        self.closed = True

    def cmd_login(self, tag, args):
        if self.authenticated:
            self.send(f"{tag} BAD Already logged in")
        elif text_of(args[0]) == USER and text_of(args[1]) == PASSWORD:
            self.authenticated = True
            self.send(f"{tag} OK [CAPABILITY {CAPABILITIES}] LOGIN completed")
        else:
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Invalid credentials")

    def scram(self, tag, plus, initial):
        if not initial:
            self.send("+ ")
            initial = self.read_line().decode()
        try:
            decoded = base64.b64decode(initial).decode()
        except Exception:
            self.send(f"{tag} BAD Invalid response")
            return
        if plus and not decoded.startswith("p=tls-server-end-point,,"):
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Channel binding is required")
            return
        if not plus and not decoded.startswith("n,,"):
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Bad GS2 header")
            return
        if "a=" in decoded:
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Authorization is not supported")
            return
        bare = decoded.split(",,", 1)[1] if ",," in decoded else decoded.split(",", 2)[-1]
        attrs = dict(piece.split("=", 1) for piece in bare.split(",") if "=" in piece)
        if attrs.get("n") != USER or not attrs.get("r"):
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Invalid credentials")
            return
        cnonce = attrs["r"]
        salt = b"fake-salt-for-tests"
        iterations = 4096
        snonce = cnonce + "srvnonce"
        server_first = f"r={snonce},s={base64.b64encode(salt).decode()},i={iterations}"
        self.send("+ " + base64.b64encode(server_first.encode()).decode())
        final_line = self.read_line()
        if final_line is None:
            return
        try:
            final = base64.b64decode(final_line.decode()).decode()
        except Exception:
            self.send(f"{tag} BAD Invalid response")
            return
        if ",p=" not in final:
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] No proof")
            return
        without_proof, proof_text = final.rsplit(",p=", 1)
        c_value = dict(piece.split("=", 1) for piece in without_proof.split(",") if "=" in piece).get("c", "")
        if plus and c_value == "biws":
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Channel binding data expected")
            return
        if not plus and c_value != "biws":
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Unexpected channel binding")
            return
        if snonce not in without_proof:
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Nonce mismatch")
            return
        auth_message = (bare + "," + server_first + "," + without_proof).encode()
        salted = hashlib.pbkdf2_hmac("sha256", PASSWORD.encode(), salt, iterations)
        client_key = hmac.new(salted, b"Client Key", hashlib.sha256).digest()
        stored_key = hashlib.sha256(client_key).digest()
        client_sig = hmac.new(stored_key, auth_message, hashlib.sha256).digest()
        expected = bytes(a ^ b for a, b in zip(client_key, client_sig))
        if not hmac.compare_digest(base64.b64encode(expected).decode(), proof_text):
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Invalid proof")
            return
        server_key = hmac.new(salted, b"Server Key", hashlib.sha256).digest()
        server_sig = hmac.new(server_key, auth_message, hashlib.sha256).digest()
        self.send("+ " + base64.b64encode(b"v=" + base64.b64encode(server_sig)).decode())
        self.read_line()
        self.authenticated = True
        self.send(f"{tag} OK AUTHENTICATE completed")

    def cmd_authenticate(self, tag, args):
        mechanism = text_of(args[0]).upper()
        if mechanism in ("SCRAM-SHA-256", "SCRAM-SHA-256-PLUS"):
            self.scram(tag, mechanism.endswith("-PLUS"), text_of(args[1]) if len(args) > 1 else None)
            return
        if mechanism != "PLAIN":
            self.send(f"{tag} NO Unsupported mechanism")
            return
        if len(args) > 1:
            response = args[1]
        else:
            self.send("+ ")
            response = self.read_line().decode()
        try:
            _, user, password = base64.b64decode(response).decode().split("\0")
        except ValueError:
            self.send(f"{tag} BAD Invalid response")
            return
        if user == USER and password == PASSWORD:
            self.authenticated = True
            self.send(f"{tag} OK AUTHENTICATE completed")
        else:
            self.send(f"{tag} NO [AUTHENTICATIONFAILED] Invalid credentials")

    def cmd_language(self, tag, args):
        if args:
            self.language = text_of(args[0]) or "EN"
            self.send("* LANGUAGE (%s)" % quote(self.language))
        else:
            self.send('* LANGUAGE ("EN" "RU")')
        self.ok(tag, "LANGUAGE")

    def cmd_compress(self, tag, args):
        if not args or (text_of(args[0]) or "").upper() != "DEFLATE":
            self.send(f"{tag} BAD Unsupported compression")
            return
        if self.compressed:
            self.send(f"{tag} NO [COMPRESSIONACTIVE] Compression already active")
            return
        self.send(f"{tag} OK DEFLATE active")
        self.compressor = zlib.compressobj(wbits=-15)
        self.decompressor = zlib.decompressobj(-15)
        self.compressed = True

    def cmd_id(self, tag, args):
        self.send('* ID ("name" "fake_imap_server" "version" "1")')
        self.ok(tag, "ID")

    def cmd_enable(self, tag, args):
        if self.selected:
            self.send(f"{tag} BAD ENABLE not allowed now.")
            return
        enabled = [a for a in args if isinstance(a, str) and a.upper() in ("UTF8=ACCEPT", "QRESYNC")]
        if any(a.upper() == "UTF8=ACCEPT" for a in enabled):
            self.utf8 = True
        self.send("* ENABLED" + "".join(" " + a for a in enabled))
        self.ok(tag, "ENABLE")

    def cmd_namespace(self, tag, args):
        self.send('* NAMESPACE (("" "/")) NIL NIL')
        self.ok(tag, "NAMESPACE")

    # ---------------------------------------------------------- the folders

