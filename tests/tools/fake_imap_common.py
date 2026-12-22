#!/usr/bin/env python3
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
"""A small IMAP server for testing the IMAP client without a real mail account.

  fake_imap_server.py CERT KEY [TLS_PORT]

TLS_PORT (default 2993) accepts TLS from the first byte. The folders live in memory while the server runs:
INBOX has a few messages, "Archive" and "Sent" are empty.

The names of the folders are in modified UTF-7 (RFC 3501, 5.1.3) until the client has sent ENABLE UTF8=ACCEPT,
then in UTF-8. INBOX has a message with an encoded subject and sender and one with an attachment (RFC 2231 name)
and an inline picture.

Rules of the server (the tests rely on them):
  user "user@example.com", password "secret" (LOGIN and AUTHENTICATE PLAIN);
  LITERAL+ is not offered: every literal of the client waits for "+";
  a command line longer than 8000 bytes (without the literals) gets BAD, like the limits of the real servers;
  the folders with these names do something instead of their command (with any command that names a folder):
    "fake-drop"        the connection is closed at once, without an answer
    "fake-bye"         "* BYE" and the connection is closed
    "fake-new-message" a message is added to INBOX; the connections that have INBOX selected get "* N EXISTS"
                       at once (an unexpected update); the command gets NO
    "fake-expunge"     the last message of INBOX is removed; "* N EXPUNGE" as above; the command gets NO
    "fake-no-code"     NO [TRYCREATE] with a text
    "fake-bad"         BAD
"""
import base64
import datetime
from email import policy
from email.parser import BytesParser
import os
import re
import zlib
import hashlib
import hmac
import socket
import ssl
import sys
import threading

CERT, KEY = sys.argv[1], sys.argv[2]
PORT = int(sys.argv[3]) if len(sys.argv) > 3 else 2993
USER, PASSWORD = "user@example.com", "secret"
MAX_LINE = 8000
DEFAULT_CAPABILITIES = ("IMAP4rev1 SASL-IR AUTH=PLAIN IDLE NOTIFY ID NAMESPACE LIST-EXTENDED SPECIAL-USE CHILDREN QUOTA ACL METADATA "
                        "SORT THREAD=REFERENCES THREAD=ORDEREDSUBJECT MOVE UIDPLUS UNSELECT ENABLE UTF8=ACCEPT "
                        "ESEARCH SEARCHRES PARTIAL LIST-STATUS BINARY CONDSTORE MULTIAPPEND CATENATE "
                        "LANGUAGE ANNOTATE-EXPERIMENT-1 CONVERT COMPRESS=DEFLATE "
                        "QRESYNC ESORT SORT=DISPLAY CONTEXT=SEARCH WITHIN SAVEDATE OBJECTID PREVIEW SNIPPET "
                        "URL-PARTIAL I18NLEVEL=2 CREATE-SPECIAL-USE AUTH=SCRAM-SHA-256 AUTH=SCRAM-SHA-256-PLUS LISTRIGHTS")
CAPABILITIES = os.environ.get("FAKE_IMAP_CAPABILITIES") or DEFAULT_CAPABILITIES
SYSTEM_FLAGS = ["\\Seen", "\\Answered", "\\Flagged", "\\Deleted", "\\Draft"]
MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"]

lock = threading.RLock()
sessions = []           # the connected sessions, for the unexpected updates


class Message:
    def __init__(self, uid, subject, sender, text, flags=(), date=None, attachment=False):
        self.uid = uid
        self.subject = subject
        self.sender = sender
        self.flags = set(flags)
        self.date = date or datetime.datetime(2026, 11, 20, 10, uid % 60, tzinfo=datetime.timezone.utc)
        self.attachment = attachment
        self.text = text
        self.annotations = {}
        self.modseq = 1
        self.savedate = self.date + datetime.timedelta(hours=1)
        headers = (f"From: {sender}\r\nTo: user@example.com\r\nSubject: {subject}\r\n"
                   f"Date: {self.date.strftime('%a, %d %b %Y %H:%M:%S +0000')}\r\nMessage-ID: <{uid}@example.com>\r\n")
        if attachment:
            body = ("--b1\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n" + text + "\r\n--b1\r\n"
                    "Content-Type: application/pdf; name=\"a.pdf\"\r\nContent-Disposition: attachment; filename=\"a.pdf\"\r\n"
                    "Content-Transfer-Encoding: base64\r\n\r\nJVBERi0xLjQK\r\n--b1--\r\n")
            self.raw = headers + "MIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"b1\"\r\n\r\n" + body
        else:
            self.raw = headers + "Content-Type: text/plain; charset=UTF-8\r\n\r\n" + text + "\r\n"

    def copy(self, uid):
        result = Message(uid, self.subject, self.sender, self.text, self.flags, self.date, self.attachment)
        result.annotations = {k: dict(v) for k, v in self.annotations.items()}
        result.modseq = self.modseq
        result.savedate = self.savedate
        return result


class Folder:
    def __init__(self, name, special=None):
        self.name = name
        self.messages = []
        self.uid_validity = 1000 + len(name)
        self.uid_next = 1
        self.subscribed = False
        self.acl = {USER: "lrswipkxtecda"}
        self.metadata = {}
        self.special = special
        self.highest_modseq = 100
        self.mailbox_id = "F%d" % (2000 + sum(ord(c) for c in name))

    def add(self, message):
        message.uid = self.uid_next
        self.uid_next += 1
        self.messages.append(message)
        return message


folders = {}


def make_folders():
    inbox = Folder("INBOX")
    inbox.add(Message(0, "Hello", "Anna <anna@example.com>", "The first message.", {"\\Seen"}))
    inbox.add(Message(0, "=?UTF-8?B?0J/RgNC40LLQtdGC?=", "=?UTF-8?B?0JHQvtGA0LjRgQ==?= <boris@example.com>", "Привет", {"\\Seen", "\\Answered"}))
    inbox.add(Message(0, "Report", "Anna <anna@example.com>", "See the attachment.", (), attachment=True))
    inbox.add(Message(0, "Re: Hello", "Boris <boris@example.com>", "An answer, with a line\r\nand another one."))
    inbox.add(Message(0, "A long subject with \"quotes\" and \\ backslash", "Carl <carl@example.com>", "Text a."))
    folders["INBOX"] = inbox
    folders["Archive"] = Folder("Archive", "\\Archive")
    folders["Sent"] = Folder("Sent", "\\Sent")
    folders["Важное & Co"] = Folder("Важное & Co")


# ------------------------------------------------------------------ the syntax
class Drop(Exception):
    """The connection must be closed without a word"""


def quote(text):
    if text is None:
        return "NIL"
    if any(c in text for c in "\r\n") or any(ord(c) > 127 for c in text):
        data = text.encode()
        return "{%d}\r\n" % len(data) + data.decode()
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def tokenize(text):
    """The arguments of a command: strings, atoms and lists (Python lists)"""
    pos = 0
    stack = [[]]
    while pos < len(text):
        c = text[pos]
        if c == " ":
            pos += 1
        elif c == "(":
            stack.append([])
            pos += 1
        elif c == ")":
            if len(stack) < 2:
                raise ValueError("unbalanced )")
            done = stack.pop()
            stack[-1].append(done)
            pos += 1
        elif c == '"':
            pos += 1
            out = []
            while pos < len(text) and text[pos] != '"':
                if text[pos] == "\\":
                    pos += 1
                out.append(text[pos])
                pos += 1
            pos += 1
            stack[-1].append(("str", "".join(out)))
        elif c == "\0":                         # the place of a literal, see Session.command
            end = text.index("\0", pos + 1)
            stack[-1].append(("str", literals_of_thread.value[int(text[pos + 1:end])]))
            pos = end + 1
        else:
            m = re.match(r"[^ ()\"\[]+(\[[^\]]*\](<[0-9.]+>)?)?", text[pos:])
            if not m:
                raise ValueError("bad atom")
            stack[-1].append(m.group(0))
            pos += len(m.group(0))
    if len(stack) != 1:
        raise ValueError("unbalanced (")
    return stack[0]


literals_of_thread = threading.local()


def text_of(token):
    if isinstance(token, tuple):
        return token[1]
    if isinstance(token, str):
        return None if token.upper() == "NIL" else token
    raise ValueError("a string is expected")


def parse_set(text, largest):
    """1:3,7,9:* -> the predicate of numbers"""
    ranges = []
    for part in text.split(","):
        if ":" in part:
            a, b = part.split(":")
        else:
            a = b = part
        a = largest if a == "*" else int(a)
        b = largest if b == "*" else int(b)
        ranges.append((min(a, b), max(a, b)))
    return lambda n: any(a <= n <= b for a, b in ranges)


def parse_date(text):
    day, month, year = text.split("-")
    return datetime.date(int(year), MONTHS.index(month.capitalize()) + 1, int(day))


def match_pattern(pattern, name):
    regex = "".join(".*" if c == "*" else "[^/]*" if c == "%" else re.escape(c) for c in pattern)
    return re.fullmatch(regex, name, re.IGNORECASE if pattern.upper().startswith("INBOX") or name == "INBOX" else 0) is not None


def address_list(text):
    m = re.match(r"(.*?)\s*<(.+)@(.+)>", text)
    if not m:
        return "NIL"
    return "((%s NIL %s %s))" % (quote(m.group(1)), quote(m.group(2)), quote(m.group(3)))


def envelope(msg):
    sender = address_list(msg.sender)
    return "(%s %s %s %s %s %s NIL NIL NIL %s)" % (
        quote(msg.date.strftime("%a, %d %b %Y %H:%M:%S +0000")), quote(msg.subject), sender, sender, sender,
        address_list("<user@example.com>"), quote(f"<{msg.uid}@example.com>"))


def bodystructure(msg):
    text = '("TEXT" "PLAIN" ("CHARSET" "UTF-8") NIL NIL "8BIT" %d %d NIL NIL NIL NIL)' % (
        len(msg.text.encode()), msg.text.count("\n") + 1)
    if not msg.attachment:
        return text
    pdf = ('("APPLICATION" "PDF" ("NAME" "a.pdf") NIL NIL "BASE64" 12 NIL '
           '("ATTACHMENT" ("FILENAME*" "utf-8\'\'%D0%BE%D1%82%D1%87%D1%91%D1%82.pdf")) NIL NIL)')
    png = '("IMAGE" "PNG" NIL "<logo@example.com>" NIL "BASE64" 20 NIL ("INLINE" NIL) NIL NIL)'
    return "(%s%s%s \"MIXED\" (\"BOUNDARY\" \"b1\") NIL NIL NIL)" % (text, pdf, png)


def mutf7_encode(text):
    out, run = [], ""

    def flush():
        nonlocal run
        if run:
            out.append("&" + base64.b64encode(run.encode("utf-16-be")).decode().rstrip("=").replace("/", ",") + "-")
            run = ""
    for c in text:
        if 0x20 <= ord(c) <= 0x7E:
            flush()
            out.append("&-" if c == "&" else c)
        else:
            run += c
    flush()
    return "".join(out)


def mutf7_decode(text):
    def word(m):
        data = m.group(1)
        if not data:
            return "&"
        return base64.b64decode(data.replace(",", "/") + "=" * (-len(data) % 4)).decode("utf-16-be")
    return re.sub(r"&([^-]*)-", word, text)


def literal(data):
    return "{%d}\r\n%s" % (len(data.encode()), data)


# ------------------------------------------------------------------ the session
