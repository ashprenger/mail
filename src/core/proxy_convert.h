// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Conversion of the public proxy options to the stream layer options (internal).
//

#ifndef ASHPRENGER_MAIL_CORE_PROXY_CONVERT_H
#define ASHPRENGER_MAIL_CORE_PROXY_CONVERT_H

#include <ashprenger/mail/core/proxy.h>
#include <ashprenger/streams.hpp>

namespace ashprenger::mail::internal {
    inline streams::proxy_options to_stream_proxy(const ashprenger::mail::proxy_options& options) {
        streams::proxy_options result;
        result.kind = options.kind == ashprenger::mail::proxy_kind::socks5 ? streams::proxy_kind::socks5
            : options.kind == ashprenger::mail::proxy_kind::http_connect ? streams::proxy_kind::http_connect
            : streams::proxy_kind::none;
        result.host = options.host;
        result.port = options.port;
        result.username = options.username;
        result.password = options.password;
        result.timeout = options.timeout;
        return result;
    }
}

#endif //ASHPRENGER_MAIL_CORE_PROXY_CONVERT_H
