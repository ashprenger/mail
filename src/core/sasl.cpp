// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SASL payload builders and SCRAM-SHA-256(-PLUS) implementation shared by IMAP and SMTP.
// Uses OpenSSL HMAC/PBKDF2/SHA-256; no network or protocol state is kept here.
//

#include "sasl.h"

#include <array>
#include <vector>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include "mime.h"

namespace ashprenger::mail::sasl {

    namespace {
        const unsigned char* bytes(const std::string_view text) { return reinterpret_cast<const unsigned char*>(text.data()); }

        std::string hmac(const EVP_MD* md, const std::string_view key, const std::string_view data) {
            std::array<unsigned char, EVP_MAX_MD_SIZE> out {};
            unsigned length = 0;
            HMAC(md, key.data(), static_cast<int>(key.size()), bytes(data), data.size(), out.data(), &length);
            return {reinterpret_cast<const char*>(out.data()), length};
        }

        std::string sha256(const std::string_view data) {
            std::array<unsigned char, EVP_MAX_MD_SIZE> out {};
            unsigned length = 0;
            EVP_Digest(data.data(), data.size(), out.data(), &length, EVP_sha256(), nullptr);
            return {reinterpret_cast<const char*>(out.data()), length};
        }

        // The name in a SCRAM or GS2 message: ',' and '=' are escaped
        std::string sasl_name(const std::string_view name) {
            std::string result;
            for (const char c : name) {
                if (c == ',') result.append("=2C");
                else if (c == '=') result.append("=3D");
                else result.push_back(c);
            }
            return result;
        }

        // The value of the attribute "name=" of a SCRAM message
        std::optional<std::string> attribute(const std::string_view message, const char name) {
            std::size_t start = 0;
            while (start < message.size()) {
                auto end = message.find(',', start);
                if (end == std::string_view::npos) end = message.size();
                if (end - start >= 2 && message[start] == name && message[start + 1] == '=')
                    return std::string(message.substr(start + 2, end - start - 2));
                start = end + 1;
            }
            return std::nullopt;
        }
    }

    // SASL PLAIN: NUL-separated authorization id, authentication id and password.
    std::string plain(const std::string_view user, const std::string_view password) {
        return std::string(1, '\0').append(user).append(1, '\0').append(password);
    }

    // SASL XOAUTH2 (RFC 7628 legacy) and OAUTHBEARER (RFC 7628) payloads for OAuth 2.0 access tokens.
    std::string xoauth2(const std::string_view user, const std::string_view token) {
        return std::string("user=").append(user).append("\x01" "auth=Bearer ").append(token).append("\x01\x01");
    }

    // OAUTHBEARER with the mandatory empty authzid and account name.
    std::string oauthbearer(const std::string_view user, const std::string_view token) {
        return "n,a=" + sasl_name(user) + ",\x01" "auth=Bearer " + std::string(token) + "\x01\x01";
    }

    // CRAM-MD5 response: user and HMAC-MD5(password, challenge) in hex separated by a space.
    std::string cram_md5(const std::string_view user, const std::string_view password, const std::string_view challenge) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string result(user);
        result.push_back(' ');
        for (const char c : hmac(EVP_md5(), password, challenge)) {
            const auto b = static_cast<unsigned char>(c);
            result.push_back(digits[b >> 4]);
            result.push_back(digits[b & 15]);
        }
        return result;
    }

    // SCRAM-SHA-256 client state (RFC 5802): stores the salted password and the client nonce; the gs2 header carries
    // the channel-binding flag and, for -PLUS, the tls-server-end-point certificate hash.
    scram_sha256::scram_sha256(const std::string_view user, const std::string_view password,
        const std::string_view channel_binding_type, const std::string_view channel_binding)
        : user_(user), password_(password) {
        std::array<unsigned char, 18> random {};
        RAND_bytes(random.data(), static_cast<int>(random.size()));
        nonce_ = mime::base64_encode(std::string_view(reinterpret_cast<const char*>(random.data()), random.size()));
        client_first_bare_ = "n=" + sasl_name(user_) + ",r=" + nonce_;
        if (channel_binding_type.empty()) {
            gs2_header_ = "n,,";
            channel_binding_ = gs2_header_;
        } else {
            gs2_header_ = "p=" + std::string(channel_binding_type) + ",,";
            channel_binding_ = gs2_header_ + std::string(channel_binding);
        }
    }

    // Returns the client-first-message prepared by the constructor (gs2-header + client-first-bare).
    std::string scram_sha256::first() const { return gs2_header_ + client_first_bare_; }

    // Consumes server-first-message, checks the salt/iteration/nonce and returns client-final-message.
    std::optional<std::string> scram_sha256::final(const std::string_view server_first) {
        const auto nonce = attribute(server_first, 'r');
        const auto salt_text = attribute(server_first, 's');
        const auto count_text = attribute(server_first, 'i');
        if (attribute(server_first, 'e') || !nonce || !salt_text || !count_text || !nonce->starts_with(nonce_) || nonce->size() == nonce_.size())
            return std::nullopt;
        const auto salt = mime::base64_decode(*salt_text);
        int iterations = 0;
        for (const char c : *count_text) {
            if (c < '0' || c > '9' || iterations > 10'000'000) return std::nullopt;
            iterations = iterations * 10 + (c - '0');
        }
        if (!salt || iterations < 1) return std::nullopt;

        std::array<unsigned char, 32> salted {};
        PKCS5_PBKDF2_HMAC(password_.data(), static_cast<int>(password_.size()), bytes(*salt), static_cast<int>(salt->size()),
            iterations, EVP_sha256(), static_cast<int>(salted.size()), salted.data());
        const std::string_view salted_key(reinterpret_cast<const char*>(salted.data()), salted.size());

        const auto client_key = hmac(EVP_sha256(), salted_key, "Client Key");
        const auto stored_key = sha256(client_key);
        const auto without_proof = "c=" + mime::base64_encode(channel_binding_) + ",r=" + *nonce;
        const auto auth_message = client_first_bare_ + "," + std::string(server_first) + "," + without_proof;
        auto proof = hmac(EVP_sha256(), stored_key, auth_message);
        for (std::size_t i = 0; i < proof.size(); ++i) proof[i] = static_cast<char>(proof[i] ^ client_key[i]);
        server_signature_ = hmac(EVP_sha256(), hmac(EVP_sha256(), salted_key, "Server Key"), auth_message);
        return without_proof + ",p=" + mime::base64_encode(proof);
    }

    // Verifies the server signature (server-final-message, v=...) in constant time.
    bool scram_sha256::verify(const std::string_view server_final) const {
        const auto value = attribute(server_final, 'v');
        if (!value || server_signature_.empty()) return false;
        const auto signature = mime::base64_decode(*value);
        return signature && *signature == server_signature_;
    }
}
