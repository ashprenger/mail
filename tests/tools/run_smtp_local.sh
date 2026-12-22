#!/bin/sh
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
# Runs the SMTP test against the local server and checks the messages it has received.
#   tests/tools/run_smtp_local.sh [path of the program "mail"]
set -e
here=$(cd "$(dirname "$0")" && pwd)
program=${1:-"$here/../../cmake-build-debug/mail"}
work=$(mktemp -d)
trap 'kill $server 2>/dev/null; rm -rf "$work"' EXIT

openssl req -x509 -newkey rsa:2048 -nodes -keyout "$work/key.pem" -out "$work/cert.pem" -days 2 -subj "/CN=localhost" 2>/dev/null
mkdir "$work/out"
python3 "$here/fake_smtp_server.py" "$work/cert.pem" "$work/key.pem" "$work/out" > "$work/server.log" 2>&1 &
server=$!
sleep 1

status=0
"$program" smtp-local | grep -vE '^[|>] ' || status=$?
python3 "$here/verify_smtp_messages.py" "$work/out" | grep -E "WRONG|problem|all right" || true
python3 "$here/verify_smtp_messages.py" "$work/out" > /dev/null || status=1
exit $status
