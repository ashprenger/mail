#!/usr/bin/env python3
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
"""Checks the messages that fake_smtp_server.py has saved while the local SMTP live test ran.

  verify_smtp_messages.py OUT_DIR

The messages are parsed by the standard library (the other side of the format) and compared with what the test has sent.
"""
import email
import email.policy
import glob
import json
import os
import sys

out = sys.argv[1]
problems = []


def check(condition, text):
    print(("OK    " if condition else "WRONG ") + text)
    if not condition:
        problems.append(text)


messages = []
for path in sorted(glob.glob(os.path.join(out, "*.eml")), key=lambda p: int(os.path.basename(p)[:-4])):
    with open(path, "rb") as f:
        raw = f.read()
    with open(path[:-4] + ".json") as f:
        envelope = json.load(f)
    messages.append((email.message_from_bytes(raw, policy=email.policy.default), envelope, raw))

by_subject = {}
for message, envelope, raw in messages:
    by_subject[str(message["Subject"])] = (message, envelope, raw)


def lines(text):
    """The text with \\n line ends, without the end of the last line (the wire format has CRLF)"""
    return text.replace("\r\n", "\n").rstrip("\n")


def find(part):
    for subject, item in by_subject.items():
        if part in subject:
            return item
    return None


check(len(messages) >= 6, "%d messages have been saved" % len(messages))
for message, envelope, raw in messages:
    check(message["Message-ID"] and message["Message-ID"].startswith("<") and message["Date"] is not None and message["MIME-Version"] == "1.0",
          "Message-ID, Date and MIME-Version are in the header of %r" % str(message["Subject"]))
    check(b"\n" not in raw.replace(b"\r\n", b""), "all the line ends are CRLF in %r" % str(message["Subject"]))
    check(max(len(line) for line in raw.split(b"\r\n")) <= 998, "no line is longer than 998 bytes in %r" % str(message["Subject"]))
    check("Bcc" not in message, "no Bcc header in %r" % str(message["Subject"]))

plain = find("text")
if plain:
    message, envelope, _ = plain
    body = message.get_body(preferencelist=("plain",))
    check(lines(body.get_content()) == "Hello!\nThis is a test of the SMTP client.", "the plain text arrives as it was written")
    check(envelope["mail_from"] == "user@example.com" and envelope["recipients"] == ["user@example.com"], "the envelope of the plain message")
    check(envelope["tls"] is True, "the plain message went through TLS")
    check(str(message["From"]) == "Live Test <user@example.com>", "From is formatted")
else:
    check(False, "the plain message is found")

national = find("Тест русского текста")
if national:
    message, envelope, _ = national
    check(str(message["Subject"]).endswith("Тест русского текста ✓"), "the national subject is decoded")
    check(message["From"].addresses[0].display_name == "Тестировщик", "the national name of the sender is decoded")
    check(message["To"].addresses[0].display_name == 'Получатель "тест"', "a name with quotes is decoded")
    check(message["X-Priority"] == "1" and message["Importance"] == "high", "the priority is in the header")
    check(message["X-Live-Test"] == "yes", "the own header is in the header")
    check(lines(message.get_body(preferencelist=("plain",)).get_content()) == "Привет, мир!\nВторая строка.", "the national text arrives")
    check("<b>мир</b>" in message.get_body(preferencelist=("html",)).get_content(), "the html arrives")
    files = {part.get_filename(): part.get_content() for part in message.iter_attachments()}
    files = {name: (lines(data) + "\n" if isinstance(data, str) else data) for name, data in files.items()}
    check(set(files) == {"отчёт.txt", "data.bin", "ashprenger-smtp-test.csv"}, "the three attachments are there with their names: %s" % sorted(files))
    check(files.get("отчёт.txt") == "данные отчёта\n", "the text attachment is the same")
    check(files.get("data.bin") == bytes(i % 256 for i in range(2048)), "the binary attachment is the same, byte by byte")
    check(files.get("ashprenger-smtp-test.csv") == "a;b\n1;2\n", "the attached file is the same, the type is taken from the extension")
    check(message.get_content_type() == "multipart/mixed", "the structure is multipart/mixed")
else:
    check(False, "the message with the national characters is found")

points = find("points")
if points:
    message, envelope, _ = points
    text = message.get_body(preferencelist=("plain",)).get_content()
    check(lines(text) == ".\n.hidden\n..two\n" + "x" * 1500 + "\nthe last line has no end", "the lines with points and the long line are the same after the dot stuffing")
    check(envelope["recipients"] == ["user@example.com"], "the same address in To and Cc is sent once")
else:
    check(False, "the message with the points is found")

refused = find("one recipient is refused")
check(refused is not None and refused[1]["recipients"] == ["user@example.com"], "the refused recipient did not get the message")
check(find("after a refused message") is not None, "a message after the refusal is delivered")
check(find("must not go") is None and find("nobody answers") is None and find("too big") is None, "the refused messages are not delivered")
starttls = find("by STARTTLS")
check(starttls is not None and starttls[1]["tls"] is True, "the message by STARTTLS was sent through TLS")

# ---------------------------------------------------------------- the extensions (the local server only)
local = find("utf8 address") is not None
if local:
    message, envelope, raw = find("utf8 address")
    check("SMTPUTF8" in envelope["mail_params"].upper() and envelope["recipients"] == ["испытание@пример.рф"], "SMTPUTF8: the address goes as it is")
    check("испытание@пример.рф".encode() in raw, "SMTPUTF8: the address is in the header in UTF-8")

    item = find("idn domain")
    check(item is not None and item[1]["recipients"] == ["idn@xn--e1afmkfd.xn--p1ai"] and "SMTPUTF8" not in item[1]["mail_params"].upper(),
          "IDN: the domain goes as Punycode without SMTPUTF8")
    check(item is not None and "idn@xn--e1afmkfd.xn--p1ai" in str(item[0]["To"]), "IDN: the header has the Punycode domain")

    item = find("dsn")
    if item:
        message, envelope, _ = item
        params = envelope["mail_params"].upper()
        check(envelope["mail_from"] == "bounces@example.com", "the envelope sender is not From")
        check("RET=FULL" in params and "ENVID=ENV-1" in params, "DSN: RET and ENVID are in MAIL FROM")
        rcpt = envelope["rcpt_params"].get("user@example.com", "")
        check("NOTIFY=SUCCESS,FAILURE" in rcpt and "ORCPT=rfc822;user@example.com" in rcpt, "DSN: NOTIFY and ORCPT are in RCPT TO: %r" % rcpt)
        check(message["Disposition-Notification-To"] is not None and "user@example.com" in message["Disposition-Notification-To"], "the read receipt is asked for")
    else:
        check(False, "the message with DSN is found")

    item = find("inline picture")
    if item:
        message, _, _ = item
        related = [part for part in message.walk() if part.get_content_type() == "multipart/related"]
        check(len(related) == 1, "the inline picture is in multipart/related")
        pictures = [part for part in message.walk() if part["Content-ID"] == "<logo>"]
        check(len(pictures) == 1 and pictures[0].get_content() == bytes(range(256)) and pictures[0].get_content_disposition() == "inline",
              "the inline picture has its Content-ID, its bytes and the disposition inline")
        check("cid:logo" in message.get_body(preferencelist=("html",)).get_content(), "the html refers to the picture")
    else:
        check(False, "the message with the inline picture is found")

    item = find("big file")
    if item:
        message, envelope, _ = item
        files = {part.get_filename(): part.get_content() for part in message.iter_attachments()}
        check(files.get("ashprenger-big.bin") == bytes(i * 7 % 256 for i in range(600000)), "the big file arrives byte by byte")
        check(envelope["bdat"] is True, "the big file went by BDAT (CHUNKING)")
    else:
        check(False, "the message with the big file is found")

    item = find("transform")
    check(item is not None and item[0]["X-Signed"] == "yes", "the transformation of the text has been applied")

    item = find("eightbit by data")
    if item:
        message, envelope, _ = item
        body = message.get_body(preferencelist=("plain",))
        check("BODY=8BITMIME" in envelope["mail_params"].upper() and body["Content-Transfer-Encoding"] == "8bit", "8BITMIME: the text goes as 8bit")
        check(lines(body.get_content()) == "Привет по DATA", "the 8bit text arrives")
        check(envelope["bdat"] is False, "the message without CHUNKING went by DATA")
    else:
        check(False, "the 8bit message is found")

    for subject in ("outbox busy recipient", "outbox busy data", "outbox dropped data"):
        check(find(subject) is not None, "the outbox has delivered %r after the repetition" % subject)
    busy = find("outbox busy recipient")
    check(busy is not None and sorted(busy[1]["recipients"]) == ["busy2@example.com"], "only the refused recipient got the repeated message")
    check(sum(1 for subject in by_subject if "outbox pool" in subject) == 6, "the pool of the outbox has sent 6 messages")
    ids = [str(m["Message-ID"]) for m, _, _ in messages if "outbox busy recipient" in str(m["Subject"])]
    check(len(ids) == 2 and ids[0] == ids[1], "the Message-ID is the same in all the tries")

print()
print("all right" if not problems else "%d problem(s)" % len(problems))
sys.exit(1 if problems else 0)
