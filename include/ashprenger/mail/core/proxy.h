// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The proxy settings of the clients (S8), the same in both. The stream layer of ashprenger does the handshake.
//

#ifndef ASHPRENGER_MAIL_CORE_PROXY_H
#define ASHPRENGER_MAIL_CORE_PROXY_H

#include <chrono>
#include <cstdint>
#include <string>

namespace ashprenger::mail {
    enum class proxy_kind { none, socks5, http_connect };

    struct proxy_options {
        proxy_kind kind {proxy_kind::none};
        std::string host;
        uint16_t port {0};
        std::string username;
        std::string password;
        std::chrono::milliseconds timeout {30000};
    };
}

#endif //ASHPRENGER_MAIL_CORE_PROXY_H
