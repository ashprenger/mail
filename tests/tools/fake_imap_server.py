#!/usr/bin/env python3
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
"""A small IMAP server for testing the IMAP client without a real mail account.

  fake_imap_server.py CERT KEY [TLS_PORT]

TLS_PORT (default 2993) accepts TLS from the first byte. The folders live in memory while the server runs:
INBOX has a few messages, "Archive" and "Sent" are empty.

The implementation is split by groups:
  fake_imap_common.py      the data model (Message, Folder), the syntax helpers and the shared state;
  fake_imap_core.py        the connection loop, dispatching and the basic commands (CAPABILITY, LOGIN, AUTH...);
  fake_imap_mailbox.py     folders: LIST, STATUS, SELECT, APPEND, CREATE, ACL, metadata...;
  fake_imap_extensions.py  ANNOTATE, CONVERT, compression, language helpers;
  fake_imap_query.py       SEARCH, SORT, THREAD, FETCH, STORE, COPY/MOVE, EXPUNGE.

Rules of the server (the tests rely on them):
  user "user@example.com", password "secret" (LOGIN and AUTHENTICATE PLAIN/SCRAM);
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
import socket
import ssl
import threading

from fake_imap_common import CERT, KEY, PORT, lock, make_folders, sessions
from fake_imap_core import CoreMixin
from fake_imap_extensions import ExtensionMixin
from fake_imap_mailbox import MailboxMixin
from fake_imap_query import QueryMixin


class Session(CoreMixin, MailboxMixin, ExtensionMixin, QueryMixin):
    pass

def serve(client, context):
    try:
        sock = context.wrap_socket(client, server_side=True)
    except (ssl.SSLError, OSError):
        client.close()
        return
    session = Session(sock)
    with lock:
        sessions.append(session)
    session.run()


def main():
    make_folders()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(CERT, KEY)
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("127.0.0.1", PORT))
    server.listen(16)
    print(f"fake IMAP server on {PORT}", flush=True)
    while True:
        client, _ = server.accept()
        threading.Thread(target=serve, args=(client, context), daemon=True).start()


if __name__ == "__main__":
    main()
