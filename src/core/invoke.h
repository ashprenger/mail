// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Calls the callback of the user, whatever kind it is (internal).
//

#ifndef ASHPRENGER_MAIL_CORE_INVOKE_H
#define ASHPRENGER_MAIL_CORE_INVOKE_H

#include <memory>
#include <string>
#include <variant>

#include <ashprenger/mail/core/callbacks.h>

namespace ashprenger::mail::internal {
    template <typename Object>
    void invoke(const basic_callback_t<Object>& callback, const error_code& ec, const std::string& message, const std::shared_ptr<Object>& obj) {
        if (const auto* status = std::get_if<status_lambda_t>(&callback)) {
            if (*status) (*status)(ec, message);
        } else if (const auto* with_object = std::get_if<basic_object_lambda_t<Object>>(&callback)) {
            if (*with_object) (*with_object)(ec, message, obj);
        } else if (const auto* with_json = std::get_if<json_lambda_t>(&callback)) {
            if (*with_json) (*with_json)(ec, message, obj ? obj->as_json() : json::object());
        }
    }
}

#endif //ASHPRENGER_MAIL_CORE_INVOKE_H
