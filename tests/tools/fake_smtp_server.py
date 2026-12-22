#!/usr/bin/env python3
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
"""A small SMTP server for testing the SMTP client without a real mail account.

  fake_smtp_server.py CERT KEY OUT_DIR [TLS_PORT STARTTLS_PORT]

TLS_PORT accepts TLS from the first byte, STARTTLS_PORT starts in plain text and offers STARTTLS (defaults 2465, 2587).
Two more ports: 2521 greets with 421 and closes, 2522 is a plain server without STARTTLS.
Every accepted message is saved to OUT_DIR as N.eml with N.json (the envelope and its parameters).

Rules of the server (the tests rely on them):
  user "user@example.com", password "secret", OAuth token "goodtoken"; AUTH is offered only on an encrypted connection
  (PLAIN LOGIN XOAUTH2 OAUTHBEARER SCRAM-SHA-256 CRAM-MD5); MAIL needs authentication; the limit of SIZE is 1000000 bytes;
  the TLS port offers PIPELINING, CHUNKING, DSN, SMTPUTF8, 8BITMIME, ENHANCEDSTATUSCODES; the STARTTLS port only
  8BITMIME and ENHANCEDSTATUSCODES (so both ways of sending are tested).
  EHLO names: "helo-only" gets 502 (HELO works), "mixed" a reply with two codes, "long" a line of 100 KB,
  "many" 1500 lines.
  Recipients: "reject" - 550; "busy" - 451 the first time; "hang" - no answer; "drop" - the connection is closed;
  "databusy" - 451 after the data the first time; "datadrop" - the connection is closed in the middle of the data
  the first time. An address that is not ASCII needs SMTPUTF8 in MAIL.
"""
import base64
import hashlib
import hmac
import json
import os
import socket
import ssl
import sys
import threading
import time

CERT, KEY, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
TLS_PORT = int(sys.argv[4]) if len(sys.argv) > 4 else 2465
STARTTLS_PORT = int(sys.argv[5]) if len(sys.argv) > 5 else 2587
BYE_PORT, PLAIN_PORT = 2521, 2522
SIZE_LIMIT = 1000000
USER, PASSWORD = b"user@example.com", b"secret"
counter = 0
lock = threading.Lock()
seen = {}       # how many times a "first time" rule has been met


def first_time(key):
    with lock:
        seen[key] = seen.get(key, 0) + 1
        return seen[key] == 1


context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(CERT, KEY)


class Closed(Exception):
    pass


class Session:
    def __init__(self, sock, tls, kind):
        self.sock = sock
        self.tls = tls
        self.kind = kind            # "tls", "starttls" or "plain"
        self.buf = b""
        self.authenticated = False
        self.reset()

    def reset(self):
        self.sender = None
        self.mail_params = ""
        self.recipients = []
        self.rcpt_params = {}
        self.chunks = []

    def send(self, text):
        self.sock.sendall((text + "\r\n").encode())

    def raw_line(self):
        while b"\r\n" not in self.buf:
            data = self.sock.recv(65536)
            if not data:
                raise Closed()
            self.buf += data
        line, self.buf = self.buf.split(b"\r\n", 1)
        return line

    def line(self):
        return self.raw_line().decode("utf-8", errors="surrogateescape")

    def exactly(self, size):
        while len(self.buf) < size:
            data = self.sock.recv(65536)
            if not data:
                raise Closed()
            self.buf += data
        data, self.buf = self.buf[:size], self.buf[size:]
        return data

    def extensions(self):
        lines = ["SIZE %d" % SIZE_LIMIT, "8BITMIME", "ENHANCEDSTATUSCODES"]
        if self.kind == "tls":
            lines += ["PIPELINING", "CHUNKING", "DSN", "SMTPUTF8"]
        if self.tls:
            lines.append("AUTH PLAIN LOGIN XOAUTH2 OAUTHBEARER SCRAM-SHA-256 CRAM-MD5")
        elif self.kind == "starttls":
            lines.append("STARTTLS")
        return lines

    def multiline(self, lines):
        for i, text in enumerate(lines):
            self.send("250%s%s" % ("-" if i < len(lines) - 1 else " ", text))

    def run(self):
        self.send("220 localhost ESMTP fake server")
        try:
            self.loop()
        except Closed:
            pass

    def loop(self):
        while True:
            line = self.line()
            verb = line.split(" ", 1)[0].upper()
            argument = line.split(" ", 1)[1] if " " in line else ""
            if verb == "EHLO":
                if argument == "helo-only":
                    self.send("502 5.5.1 Command not implemented")
                elif argument == "mixed":
                    self.send("250-localhost")
                    self.send("251 SIZE 100")
                elif argument == "long":
                    self.send("250 " + "x" * 100000)
                elif argument == "many":
                    self.multiline(["localhost"] + ["X-EXTENSION-%d" % i for i in range(1500)])
                else:
                    self.multiline(["localhost greets " + argument] + self.extensions())
            elif verb == "HELO":
                self.send("250 localhost")
            elif verb == "STARTTLS":
                if self.tls or self.kind != "starttls":
                    self.send("503 5.5.1 Not now")
                    continue
                if self.buf:
                    self.send("503 5.5.1 Garbage after STARTTLS")
                    return
                self.send("220 2.0.0 Ready to start TLS")
                self.sock = context.wrap_socket(self.sock, server_side=True)
                self.tls = True
                self.reset()
                self.authenticated = False
            elif verb == "AUTH":
                self.auth(line)
            elif verb == "MAIL":
                self.mail(line)
            elif verb == "RCPT":
                if not self.rcpt(line):
                    return
            elif verb == "DATA":
                if self.sender is None:
                    self.send("503 5.5.1 Need MAIL first")
                    continue
                if not self.recipients:
                    self.send("554 5.5.1 No valid recipients")
                    continue
                self.send("354 End data with <CR><LF>.<CR><LF>")
                if not self.data():
                    return
            elif verb == "BDAT":
                if self.kind != "tls" or self.sender is None:
                    self.send("503 5.5.1 Not now")
                    continue
                words = argument.split()
                self.chunks.append(self.exactly(int(words[0])))
                if len(words) > 1 and words[1].upper() == "LAST":
                    if not self.store(b"".join(self.chunks), True):
                        return
                else:
                    self.send("250 2.0.0 %d bytes received" % int(words[0]))
            elif verb == "RSET":
                self.reset()
                self.send("250 2.0.0 OK")
            elif verb == "NOOP":
                self.send("250 2.0.0 OK")
            elif verb == "QUIT":
                self.send("221 2.0.0 Bye")
                return
            else:
                self.send("500 5.5.1 Command not recognized")

    def mail(self, line):
        if not self.authenticated:
            self.send("530 5.7.0 Authentication required")
            return
        if self.sender is not None:
            self.send("503 5.5.1 Nested MAIL command")
            return
        params = line[line.index(">") + 1:].strip()
        upper = params.upper().split()
        size = 0
        for word in upper:
            if word.startswith("SIZE="):
                size = int(word[5:])
        if size > SIZE_LIMIT:
            self.send("552 5.3.4 Message size exceeds the limit")
            return
        sender = line[line.index("<") + 1:line.index(">")]
        if any(ord(c) > 127 for c in sender) and "SMTPUTF8" not in upper:
            self.send("553 5.6.7 SMTPUTF8 is needed for this address")
            return
        self.sender = sender
        self.mail_params = params
        self.send("250 2.1.0 OK")

    def rcpt(self, line):
        if self.sender is None:
            self.send("503 5.5.1 Need MAIL first")
            return True
        address = line[line.index("<") + 1:line.index(">")]
        if "hang" in address:
            time.sleep(60)
            return False
        if "drop" in address and "datadrop" not in address:
            return False
        if any(ord(c) > 127 for c in address) and "SMTPUTF8" not in self.mail_params.upper():
            self.send("553 5.6.7 SMTPUTF8 is needed for this address")
        elif "reject" in address:
            self.send("550 5.1.1 No such user here")
        elif "busy" in address and "databusy" not in address and first_time("rcpt " + address):
            self.send("451 4.2.1 Try again later")
        else:
            self.recipients.append(address)
            self.rcpt_params[address] = line[line.index(">") + 1:].strip()
            self.send("250 2.1.5 OK")
        return True

    def data(self):
        drop = any("datadrop" in r for r in self.recipients) and first_time("datadrop")
        chunks = []
        while True:
            line = self.raw_line()
            if drop and len(chunks) > 3:
                return False
            if line == b".":
                break
            chunks.append(line[1:] if line.startswith(b".") else line)
        return self.store(b"\r\n".join(chunks) + b"\r\n", False)

    def store(self, body, bdat):
        global counter
        if any("databusy" in r for r in self.recipients) and first_time("databusy"):
            self.reset()
            self.send("451 4.3.0 Try again later")
            return True
        with lock:
            counter += 1
            number = counter
        with open("%s/%d.eml" % (OUT, number), "wb") as f:
            f.write(body)
        with open("%s/%d.json" % (OUT, number), "w") as f:
            json.dump({"mail_from": self.sender, "mail_params": self.mail_params, "recipients": self.recipients,
                       "rcpt_params": self.rcpt_params, "tls": self.tls, "bdat": bdat}, f, ensure_ascii=False)
        self.reset()
        self.send("250 2.0.0 OK queued as %d" % number)
        return True

    def auth(self, line):
        parts = line.split()
        method = parts[1].upper() if len(parts) > 1 else ""
        if not self.tls:
            self.send("538 5.7.11 Encryption required")
            return
        ok = False
        if method == "PLAIN":
            initial = parts[2] if len(parts) > 2 else (self.send("334 ") or self.line())
            fields = base64.b64decode(initial).split(b"\0")
            ok = len(fields) == 3 and fields[1] == USER and fields[2] == PASSWORD
        elif method == "LOGIN":
            self.send("334 " + base64.b64encode(b"Username:").decode())
            user = base64.b64decode(self.line())
            self.send("334 " + base64.b64encode(b"Password:").decode())
            ok = user == USER and base64.b64decode(self.line()) == PASSWORD
        elif method in ("XOAUTH2", "OAUTHBEARER"):
            raw = base64.b64decode(parts[2]) if len(parts) > 2 else b""
            if method == "XOAUTH2":
                ok = raw == b"user=" + USER + b"\x01auth=Bearer goodtoken\x01\x01"
            else:
                ok = raw == b"n,a=" + USER + b",\x01auth=Bearer goodtoken\x01\x01"
            if not ok:
                self.send("334 " + base64.b64encode(b'{"status":"401"}').decode())
                answer = self.line()
                if method == "OAUTHBEARER" and base64.b64decode(answer) != b"\x01":
                    self.send("501 5.5.2 Wrong answer")
                    return
        elif method == "CRAM-MD5":
            challenge = b"<1896.697170952@localhost>"
            self.send("334 " + base64.b64encode(challenge).decode())
            answer = base64.b64decode(self.line())
            ok = answer == USER + b" " + hmac.new(PASSWORD, challenge, hashlib.md5).hexdigest().encode()
        elif method == "SCRAM-SHA-256":
            ok = self.scram(parts[2] if len(parts) > 2 else "")
            if ok is None:
                return
        else:
            self.send("504 5.5.4 Unrecognized authentication type")
            return
        self.authenticated = ok
        self.send("235 2.7.0 Accepted" if ok else "535 5.7.8 Authentication credentials invalid")

    def scram(self, initial):
        client_first = base64.b64decode(initial).decode()
        if not client_first.startswith("n,,"):
            return False
        bare = client_first[3:]
        attrs = dict(item.split("=", 1) for item in bare.split(","))
        if attrs.get("n") != USER.decode():
            return False
        salt, iterations = b"fake-salt-1234", 4096
        server_first = "r=%sSERVERNONCE,s=%s,i=%d" % (attrs["r"], base64.b64encode(salt).decode(), iterations)
        self.send("334 " + base64.b64encode(server_first.encode()).decode())
        answer = self.line()
        if answer == "*":
            self.send("501 5.7.0 Authentication cancelled")
            return None
        client_final = base64.b64decode(answer).decode()
        without_proof, proof = client_final.rsplit(",p=", 1)
        salted = hashlib.pbkdf2_hmac("sha256", PASSWORD, salt, iterations)
        client_key = hmac.new(salted, b"Client Key", hashlib.sha256).digest()
        stored_key = hashlib.sha256(client_key).digest()
        auth_message = (bare + "," + server_first + "," + without_proof).encode()
        signature = hmac.new(stored_key, auth_message, hashlib.sha256).digest()
        recovered = bytes(a ^ b for a, b in zip(base64.b64decode(proof), signature))
        if hashlib.sha256(recovered).digest() != stored_key:
            return False
        server_key = hmac.new(salted, b"Server Key", hashlib.sha256).digest()
        server_signature = hmac.new(server_key, auth_message, hashlib.sha256).digest()
        self.send("334 " + base64.b64encode(b"v=" + base64.b64encode(server_signature)).decode())
        self.line()
        return True


def serve(port, kind):
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("127.0.0.1", port))
    server.listen(16)
    while True:
        sock, _ = server.accept()

        def handle(sock=sock):
            try:
                if kind == "bye":
                    sock.sendall(b"421 4.3.2 Service not available, closing\r\n")
                    return
                if kind == "tls":
                    sock = context.wrap_socket(sock, server_side=True)
                Session(sock, kind == "tls", kind).run()
            except Exception as error:
                print("session error:", error, flush=True)
            finally:
                try:
                    sock.close()
                except Exception:
                    pass

        threading.Thread(target=handle, daemon=True).start()


for port, kind in ((TLS_PORT, "tls"), (BYE_PORT, "bye"), (PLAIN_PORT, "plain")):
    threading.Thread(target=serve, args=(port, kind), daemon=True).start()
print("ready", flush=True)
serve(STARTTLS_PORT, "starttls")
