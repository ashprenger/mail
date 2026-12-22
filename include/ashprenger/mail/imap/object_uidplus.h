// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// UIDPLUS (RFC 4315): APPENDUID and COPYUID response codes as an object.
//

#ifndef ASHPRENGER_MAIL_IMAP_OBJECT_UIDPLUS_H
#define ASHPRENGER_MAIL_IMAP_OBJECT_UIDPLUS_H

#include <memory>
#include <optional>
#include <string>

#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {

    // The UIDPLUS result of APPEND, COPY or MOVE: the UIDVALIDITY, the appended UIDs (APPENDUID) and the source
    // and destination UIDs (COPYUID). The fields that the server has not sent are empty.
    class uidplus : public object {
        friend struct detail::access;

        std::optional<uint64_t> uid_validity_;
        std::optional<message_set> appended_;
        std::optional<message_set> source_;
        std::optional<message_set> destination_;

        uidplus() : object(t_uidplus) {}

    public:
        [[nodiscard]] std::optional<uint64_t> uid_validity() const { return uid_validity_; }
        // APPENDUID: the UIDs of the appended messages (a set: MULTIAPPEND may append several)
        [[nodiscard]] const std::optional<message_set>& appended_uids() const { return appended_; }
        // APPENDUID when one message has been appended
        [[nodiscard]] std::optional<uint64_t> appended_uid() const;
        // COPYUID: the UIDs of the source messages and the UIDs they have got in the destination
        [[nodiscard]] const std::optional<message_set>& source_uids() const { return source_; }
        [[nodiscard]] const std::optional<message_set>& destination_uids() const { return destination_; }

        // {"UIDPLUS": {"uid_validity": 1, "appended": "5", "source": "1:2", "destination": "3:4"}}
        [[nodiscard]] json::object as_json() const override;
    };
}

#endif //ASHPRENGER_MAIL_IMAP_OBJECT_UIDPLUS_H
