// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// MIME for both clients (internal): Base64, Quoted-Printable, the encoded words of the headers (RFC 2047), the
// parameters with a character set (RFC 2231) and the conversion of a character set to UTF-8.
//

#ifndef ASHPRENGER_MAIL_CORE_MIME_H
#define ASHPRENGER_MAIL_CORE_MIME_H

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ashprenger::mail::mime {

    // ------------------------------------------------------------------ transfer encodings
    // Base64 without line breaks
    std::string base64_encode(std::string_view data);
    // Base64 in lines of 76 characters, each with CRLF, as the bodies of MIME want it
    std::string base64_lines(std::string_view data);
    // Spaces and line breaks are skipped; nullopt for a character that is not Base64
    std::optional<std::string> base64_decode(std::string_view text);

    // Quoted-Printable of a body (RFC 2045): lines of no more than 76 characters, the line ends become CRLF
    std::string qp_encode(std::string_view text);
    // A broken sequence is kept as it is, as RFC 2045 advises
    std::string qp_decode(std::string_view text);

    // ------------------------------------------------------------------ character sets
    // The text in the character set (any name: "UTF-8", "koi8-r", "windows-1251", "ISO-8859-5"...) as UTF-8.
    // nullopt if the character set is not known. Bytes that cannot be converted become U+FFFD.
    std::optional<std::string> to_utf8(std::string_view data, std::string_view charset);

    // ------------------------------------------------------------------ headers
    // RFC 2047: "=?UTF-8?B?...?=" words of no more than 75 characters, folded with CRLF SP; UTF-8 characters are not cut
    std::string encode_words(std::string_view utf8);
    // The text as it is if it is printable ASCII, else encoded words
    std::string header_text(std::string_view utf8);
    // The same, but the text that is not printable ASCII goes as it is when the server takes 8bit headers
    // (8BITMIME, RFC 6152): the reader shows it in UTF-8, and the header stays readable
    std::string header_text(std::string_view utf8, bool eight_bit);
    // The text of a header with encoded words (B and Q, any known character set) in UTF-8; the spaces between
    // two encoded words are removed. A word that cannot be decoded is kept as it is.
    std::string decode_header(std::string_view text);

    // ------------------------------------------------------------------ international domains
    // IDNA (RFC 5891, RFC 3492): the domain with the labels that are not ASCII as "xn--" Punycode,
    // e.g. a non-ASCII domain becomes its "xn--..." form. ASCII letters are made lower case; the other characters
    // are taken as they are (the user gives the domain in its usual form, without the normalisation of IDNA2008).
    // nullopt if the text is not UTF-8.
    std::optional<std::string> idn_to_ascii(std::string_view domain);

    // RFC 2231: the value of the parameter `name` of a header (e.g. filename of Content-Disposition), in UTF-8.
    // The parameters are pairs of the name (in any case) and the value without the quotes; "name", "name*",
    // "name*0", "name*0*", "name*1*"... are understood. nullopt if there is no such parameter.
    std::optional<std::string> parameter(const std::vector<std::pair<std::string, std::string>>& parameters, std::string_view name);
}

#endif //ASHPRENGER_MAIL_CORE_MIME_H
