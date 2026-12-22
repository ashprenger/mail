// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// SMTP client: the enums that the user works with.
//

#ifndef ASHPRENGER_MAIL_SMTP_CORE_H
#define ASHPRENGER_MAIL_SMTP_CORE_H

#include <ashprenger/mail/message/message.h>

namespace ashprenger::mail::smtp {
    // The message classes live in the shared message module (ashprenger::mail); the old names stay for the users
    // of the SMTP client
    using mail::attachment;
    using mail::delivery_notification;
    using mail::message;
    using mail::priority;
    namespace dsn = mail::dsn;

    // How the connection is protected
    enum class security {
        tls,        // encrypted from the first byte (usually port 465)
        starttls,   // plain at first, encrypted by the STARTTLS command (usually port 587)
        none        // not encrypted (port 25); the password goes in the open, use it only in a trusted network
    };

    // The ways to prove who you are
    enum class auth_method {
        plain,      // user name and password
        login,      // user name and password, the older way
        oauth,      // the token of OAuth 2.0 (XOAUTH2), as Gmail and Outlook want it
        oauthbearer,// the token of OAuth 2.0 by the standard (OAUTHBEARER, RFC 7628)
        scram_sha256,// user name and password; the password never goes to the server (SCRAM-SHA-256, RFC 7677)
        cram_md5    // user name and password, the old challenge-response way (CRAM-MD5); only for old servers
    };

}

#endif //ASHPRENGER_MAIL_SMTP_CORE_H
