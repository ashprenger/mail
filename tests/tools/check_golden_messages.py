#!/usr/bin/env python3
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
"""Reads the golden messages of smtp_render_test with the parser of Python and checks what they must contain.

  check_golden_messages.py DIR
"""
import email
import email.policy
import os
import sys

folder = sys.argv[1]
problems = []


def check(condition, text):
    print(("OK    " if condition else "WRONG ") + text)
    if not condition:
        problems.append(text)


def load(name):
    with open(os.path.join(folder, name + ".eml"), "rb") as f:
        raw = f.read()
    return email.message_from_bytes(raw, policy=email.policy.default), raw


def text_of(message, kind="plain"):
    return message.get_body(preferencelist=(kind,)).get_content().replace("\r\n", "\n").rstrip("\n")


for name in sorted(os.listdir(folder)):
    if not name.endswith(".eml"):
        continue
    message, raw = load(name[:-4])
    header = raw.split(b"\r\n\r\n", 1)[0]
    check(b"\n" not in raw.replace(b"\r\n", b""), name + ": all the line ends are CRLF")
    check(max(len(line) for line in raw.split(b"\r\n")) <= 998, name + ": no line is longer than 998 bytes")
    check(all(len(line) <= 78 or b"=?" in line or b" " not in line.strip() for line in header.split(b"\r\n")),
          name + ": the header lines are folded at 78 where they can be")
    check(message["MIME-Version"] == "1.0" and message["Message-ID"] == "<fixed@example.com>", name + ": MIME-Version and Message-ID")
    check(not message.defects and all(not part.defects for part in message.walk()), name + ": no defects: %s" % message.defects)

message, _ = load("ascii")
check(text_of(message) == "Hello!\nThe second line.\n.A point at the beginning.", "ascii: the text")

message, _ = load("national-qp")
check(message["Subject"] == "Привет", "national-qp: the subject is decoded")
part = message.get_body(preferencelist=("plain",))
check(part["Content-Transfer-Encoding"] == "quoted-printable" and text_of(message) == "Mostly ASCII text with a word: café. And more English words, so that the text is long.\nСтрока",
      "national-qp: a text that is mostly ASCII goes as Quoted-Printable")

message, _ = load("national-base64")
check(message.get_body(preferencelist=("plain",))["Content-Transfer-Encoding"] == "base64"
      and text_of(message) == "Это письмо полностью на русском языке, поэтому Base64 короче.", "national-base64: a national text goes as Base64")

message, _ = load("national-8bit")
check(message.get_body(preferencelist=("plain",))["Content-Transfer-Encoding"] == "8bit" and text_of(message) == "Текст на русском.",
      "national-8bit: with 8BITMIME the text goes as it is")

message, _ = load("html-alternative")
check(message.get_content_type() == "multipart/alternative" and text_of(message) == "Plain" and text_of(message, "html") == "<p>Html</p>",
      "html-alternative: the structure and the texts")

message, _ = load("inline-related")
types = [part.get_content_type() for part in message.walk()]
check(types == ["multipart/alternative", "text/plain", "multipart/related", "text/html", "image/png"], "inline-related: the structure %s" % types)
picture = [part for part in message.walk() if part.get_content_type() == "image/png"][0]
check(picture["Content-ID"] == "<pic>" and picture.get_content_disposition() == "inline"
      and picture.get_content() == bytes(i % 256 for i in range(300)), "inline-related: the picture")

message, _ = load("attachments")
files = {part.get_filename(): part.get_content() for part in message.iter_attachments()}
check(set(files) == {"отчёт.pdf", 'a "quoted" name.bin', "attached.txt"}, "attachments: the names %s" % sorted(files))
check(files.get("отчёт.pdf") == bytes(i % 256 for i in range(300)), "attachments: the bytes of the first file")
check(files.get('a "quoted" name.bin') == b"x", "attachments: a name with quotes")
check(files.get("attached.txt", "").replace("\r\n", "\n") == "the content of the file\n", "attachments: the file that is read in blocks")

message, _ = load("long-lines")
check(message["Subject"] == "A very long subject that has many words in it so that the header must be folded at the spaces",
      "long-lines: the folded subject is the same")
check(text_of(message) == "x" * 1200 + "\nshort", "long-lines: the long line of the text is the same")

message, _ = load("utf8-addresses")
check(message["From"].addresses[0].addr_spec == "sender@xn--e1afmkfd.xn--p1ai" and str(message["To"]) == "anna@xn--e1afmkfd.xn--p1ai",
      "utf8-addresses: without SMTPUTF8 the domains are Punycode")
message, raw = load("utf8-addresses-smtputf8")
check("anna@пример.рф".encode() in raw and message["From"].addresses[0].display_name == "Отправитель", "utf8-addresses-smtputf8: the addresses go in UTF-8")

message, _ = load("headers")
check(message["Cc"].addresses[0].display_name == "Bob, Jr." and message["Reply-To"].addresses[0].addr_spec == "reply@example.com",
      "headers: Cc and Reply-To")
check(message["X-Priority"] == "1" and "sender@example.com" in message["Disposition-Notification-To"]
      and message["List-Unsubscribe"] == "<mailto:off@example.com>", "headers: the priority, the read receipt and an own header")

print()
print("all right" if not problems else "%d problem(s)" % len(problems))
sys.exit(1 if problems else 0)
