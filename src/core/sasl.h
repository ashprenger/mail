// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SASL for both clients (internal): the texts of the ways of authentication (RFC 4422) that are made on the side of
// the client. The texts are given without Base64: the protocol encodes them.
//

#ifndef ASHPRENGER_MAIL_CORE_SASL_H
#define ASHPRENGER_MAIL_CORE_SASL_H

#include <optional>
#include <string>
#include <string_view>

namespace ashprenger::mail::sasl {

    // PLAIN (RFC 4616): "\0user\0password"
    std::string plain(std::string_view user, std::string_view password);
    // XOAUTH2 of Google and Microsoft
    std::string xoauth2(std::string_view user, std::string_view token);
    // OAUTHBEARER (RFC 7628); on an error the server sends a challenge and the client answers with "\x01"
    std::string oauthbearer(std::string_view user, std::string_view token);
    // CRAM-MD5 (RFC 2195): "user <HMAC-MD5 of the challenge in hex>"
    std::string cram_md5(std::string_view user, std::string_view password, std::string_view challenge);

    // SCRAM-SHA-256 (RFC 7677) without channel binding. The password is used as it is (SASLprep is not done:
    // a password of ASCII characters is the same with it).
    class scram_sha256 {
        std::string user_, password_, nonce_, client_first_bare_, server_signature_;
        std::string gs2_header_, channel_binding_;

    public:
        // channel_binding: empty for plain SCRAM-SHA-256, otherwise the raw data of tls-server-end-point
        scram_sha256(std::string_view user, std::string_view password,
            std::string_view channel_binding_type = {}, std::string_view channel_binding = {});
        // The first message of the client
        [[nodiscard]] std::string first() const;
        // The answer to the first message of the server; nullopt if that message is wrong (another nonce, no salt,
        // an error "e=" of the server)
        [[nodiscard]] std::optional<std::string> final(std::string_view server_first);
        // The last message of the server proves that it knows the password too
        [[nodiscard]] bool verify(std::string_view server_final) const;
    };
}

#endif //ASHPRENGER_MAIL_CORE_SASL_H
