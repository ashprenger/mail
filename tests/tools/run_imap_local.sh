#!/bin/sh
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
# Runs the IMAP test against the local server tests/tools/fake_imap_server.py.
#   tests/tools/run_imap_local.sh [path of the program "mail"] [filter]
set -e
here=$(cd "$(dirname "$0")" && pwd)
program=${1:-"$here/../../cmake-build-debug/mail"}
work=$(mktemp -d)
trap 'kill $server 2>/dev/null; rm -rf "$work"' EXIT

openssl req -x509 -newkey rsa:2048 -nodes -keyout "$work/key.pem" -out "$work/cert.pem" -days 2 -subj "/CN=localhost" 2>/dev/null
python3 "$here/fake_imap_server.py" "$work/cert.pem" "$work/key.pem" > "$work/server.log" 2>&1 &
server=$!
sleep 1

MAIL_LIVE_TEST_THREADS=${MAIL_LIVE_TEST_THREADS:-4} "$program" imap-local ${2:+"$2"}
