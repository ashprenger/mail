// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP AUTHENTICATE state machine (PLAIN, LOGIN, OAuth 2.0, CRAM-MD5 and SCRAM-SHA-256 with channel binding).
// The class below performs the SASL exchange with continuation requests (+) from the server.
//

#include "auth.h"

#include <optional>

#include "mime.h"
#include "sasl.h"
#include "session.h"

namespace ashprenger::mail::imap::detail {
    namespace {
        std::string mechanism_name(const auth_method method) {
            switch (method) {
                case auth_method::plain: return "PLAIN";
                case auth_method::login: return "LOGIN";
                case auth_method::oauth: return "XOAUTH2";
                case auth_method::oauthbearer: return "OAUTHBEARER";
                case auth_method::scram_sha256: return "SCRAM-SHA-256";
                case auth_method::scram_sha256_plus: return "SCRAM-SHA-256-PLUS";
                case auth_method::cram_md5: return "CRAM-MD5";
            }
            return {};
        }

        std::string encoded(const std::string& raw) {
            return mime::base64_encode(raw);
        }
    }

    // One AUTHENTICATE command: sends the initial response, handles server challenges and reports the final tagged
    // result. SCRAM-SHA-256(-PLUS) uses two client messages and verifies the server signature.
    class request_authenticate final : public request_connected {
        auth_method method_;
        std::string user_, secret_;
        bool initial_sent_ {false};
        int step_ {0};
        std::shared_ptr<sasl::scram_sha256> scram_;
        bool scram_first_sent_ {false};
        bool scram_final_sent_ {false};
        bool scram_verified_ {false};

        std::string initial_payload() const {
            switch (method_) {
                case auth_method::plain: return sasl::plain(user_, secret_);
                case auth_method::oauth: return sasl::xoauth2(user_, secret_);
                case auth_method::oauthbearer: return sasl::oauthbearer(user_, secret_);
                case auth_method::scram_sha256:
                case auth_method::scram_sha256_plus: return scram_->first();
                default: return {};
            }
        }

        std::string cancel_or_empty(const std::string& text = {}) {
            send_secret_line(text);
            return text;
        }

    public:
        request_authenticate(const std::shared_ptr<session>& conn, const auth_method method, std::string args,
            const std::string& user, const std::string& secret, callback_t callback, process_lambda_t hook,
            const bool initial_sent, std::shared_ptr<sasl::scram_sha256> scram)
            : request_connected(conn, std::move(args), std::move(callback), std::string(const_str_authenticate),
                std::nullopt, std::move(hook)),
              method_(method), user_(user), secret_(secret), initial_sent_(initial_sent), scram_(std::move(scram)) {
            if (method_ == auth_method::scram_sha256 || method_ == auth_method::scram_sha256_plus)
                scram_first_sent_ = initial_sent_;
        }

        bool on_continuation(const std::shared_ptr<lexis::line_t>& line) override {
            std::string challenge;
            if (line && !line->empty() && line->front().is_text()) challenge = line->front().text;

            switch (method_) {
                case auth_method::plain:
                    if (!initial_sent_ && step_ == 0) {
                        send_secret_line(encoded(initial_payload()));
                        ++step_;
                    } else
                        send_secret_line({});
                    return true;

                case auth_method::oauth:
                case auth_method::oauthbearer:
                    if (!initial_sent_ && step_ == 0) {
                        send_secret_line(encoded(initial_payload()));
                        ++step_;
                    } else if (method_ == auth_method::oauthbearer)
                        send_secret_line(encoded(std::string(1, '\x01')));
                    else
                        send_secret_line({});
                    return true;

                case auth_method::login:
                    if (step_ == 0) {
                        send_secret_line(encoded(user_));
                        step_ = 1;
                    } else if (step_ == 1) {
                        send_secret_line(encoded(secret_));
                        step_ = 2;
                    } else
                        send_secret_line({});
                    return true;

                case auth_method::cram_md5:
                    if (step_ == 0) {
                        const auto decoded = mime::base64_decode(challenge);
                        if (!decoded) {
                            send_secret_line("*");
                            return true;
                        }
                        send_secret_line(encoded(sasl::cram_md5(user_, secret_, *decoded)));
                        step_ = 1;
                    } else
                        send_secret_line({});
                    return true;

                case auth_method::scram_sha256:
                case auth_method::scram_sha256_plus:
                    if (!scram_first_sent_) {
                        send_secret_line(encoded(scram_->first()));
                        scram_first_sent_ = true;
                    } else if (!scram_final_sent_) {
                        const auto decoded = mime::base64_decode(challenge);
                        const auto final = decoded ? scram_->final(*decoded) : std::nullopt;
                        if (!final) {
                            send_secret_line("*");
                            return true;
                        }
                        send_secret_line(encoded(*final));
                        scram_final_sent_ = true;
                    } else if (!scram_verified_) {
                        const auto decoded = mime::base64_decode(challenge);
                        scram_verified_ = decoded && scram_->verify(*decoded);
                        send_secret_line(scram_verified_ ? std::string() : std::string("*"));
                    } else
                        send_secret_line({});
                    return true;
            }
            return false;
        }
    };

    // Factory used by command::authenticate: prepares the SASL object (including the TLS channel binding for
    // SCRAM-SHA-256-PLUS) and creates the request object.
    std::shared_ptr<request> make_authenticate_request(const std::shared_ptr<session>& conn, const auth_method method,
        const std::string& user, const std::string& secret, callback_t callback, process_lambda_t hook) {
        std::shared_ptr<sasl::scram_sha256> scram;
        if (method == auth_method::scram_sha256)
            scram = std::make_shared<sasl::scram_sha256>(user, secret);
        else if (method == auth_method::scram_sha256_plus)
            scram = std::make_shared<sasl::scram_sha256>(user, secret, "tls-server-end-point", conn ? conn->channel_binding() : std::string());
        std::optional<std::string> initial;
        switch (method) {
            case auth_method::plain: initial = sasl::plain(user, secret); break;
            case auth_method::oauth: initial = sasl::xoauth2(user, secret); break;
            case auth_method::oauthbearer: initial = sasl::oauthbearer(user, secret); break;
            case auth_method::scram_sha256:
            case auth_method::scram_sha256_plus: initial = scram->first(); break;
            default: break;
        }
        const auto caps = conn ? conn->capability() : nullptr;
        const bool sasl_ir = caps && caps->has("SASL-IR");
        const bool initial_sent = initial && sasl_ir;
        std::string args = mechanism_name(method);
        if (initial_sent) args.append(" ").append(encoded(*initial));
        return std::shared_ptr<request>(new request_authenticate(conn, method, std::move(args), user, secret,
            std::move(callback), std::move(hook), initial_sent, std::move(scram)));
    }
}
