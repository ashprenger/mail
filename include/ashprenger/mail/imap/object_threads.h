// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_THREADS_H
#define ASHPRENGER_MAIL_OBJECT_THREADS_H

#include <memory>
#include <optional>
#include <ashprenger/containers/vector.hpp>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // A message of a conversation and the messages that answer it. A message that the server does not have
    // (it has been removed, but the answers remain) has no number.
    struct thread_item {
        std::optional<uint64_t> number;
        std::vector<thread_item> replies;
    };

    // The conversations that THREAD has found. The object is a container of their first messages.
    class threads : public object, public vector<thread_item> {
        friend struct detail::access;

        threads() : object(t_threads) {}

    public:
        // {"THREADS": [{"number": 2, "replies": [{"number": 3}]}, ...]}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_OBJECT_THREADS_H
