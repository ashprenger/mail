#!/bin/sh
# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
# Builds the PDF guides for the users from their HTML sources (docs/user/*.html + style.css) with headless Chrome.
#   docs/build_pdf.sh            the guides of the mail clients
#   docs/build_pdf.sh --system   also the documents of the System library (../system/docs/*.md) to
#                                ../system/docs/user/*.pdf; needs pandoc for Markdown -> HTML
# CHROME=/path/to/chrome overrides the search of the browser.
set -e
here=$(cd "$(dirname "$0")" && pwd)

find_chrome() {
    if [ -n "$CHROME" ]; then echo "$CHROME"; return; fi
    for candidate in "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" \
                     "/Applications/Chromium.app/Contents/MacOS/Chromium" \
                     google-chrome google-chrome-stable chromium chromium-browser; do
        if [ -x "$candidate" ] || command -v "$candidate" >/dev/null 2>&1; then echo "$candidate"; return; fi
    done
    echo "Chrome or Chromium is not found; set CHROME=..." >&2
    exit 1
}
chrome=$(find_chrome)

to_pdf() {      # html pdf
    "$chrome" --headless --disable-gpu --no-pdf-header-footer --print-to-pdf="$2" "file://$1" >/dev/null 2>&1
    echo "  $2"
}

echo "The guides of the mail clients:"
for html in "$here"/user/*.html; do
    to_pdf "$html" "${html%.html}.pdf"
done

if [ "$1" = "--system" ]; then
    command -v pandoc >/dev/null 2>&1 || { echo "pandoc is needed for --system" >&2; exit 1; }
    system_docs="$here/../../system/docs"
    mkdir -p "$system_docs/user"
    cp "$here/user/style.css" "$system_docs/user/style.css"
    echo "The documents of the System library:"
    for md in "$system_docs"/*.md; do
        name=$(basename "$md" .md)
        pandoc "$md" --standalone --css style.css --metadata title="$name" -o "$system_docs/user/$name.html"
        to_pdf "$system_docs/user/$name.html" "$system_docs/user/$name.pdf"
    done
fi
