// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The three kinds of callbacks of the clients.
//

#ifndef ASHPRENGER_MAIL_CORE_CALLBACKS_H
#define ASHPRENGER_MAIL_CORE_CALLBACKS_H

#include <functional>
#include <memory>
#include <string>
#include <variant>

#include <ashprenger/json/json.hpp>
#include <ashprenger/mail/core/errors.h>

namespace ashprenger::mail {
    // Every callback gets the result of the command (an empty error_code means success) and the text that has
    // come with it from the server. The text is meant for the user as it is; error_code::message() describes the
    // kind of the error.
    //   status_lambda_t - only the result of the command;
    //   object_lambda_t - the result and the object that the command has produced (object::type() tells which one,
    //                     the user casts it to the real type);
    //   json_lambda_t   - the result and the JSON of the produced object (object::as_json()).
    using status_lambda_t = std::function<void(const error_code&, const std::string& message)>;
    using json_lambda_t = std::function<void(const error_code&, const std::string& message, json::object)>;
    template <typename Object>
    using basic_object_lambda_t = std::function<void(const error_code&, const std::string& message, const std::shared_ptr<Object>&)>;
    template <typename Object>
    using basic_callback_t = std::variant<status_lambda_t, json_lambda_t, basic_object_lambda_t<Object>>;
}

#endif //ASHPRENGER_MAIL_CORE_CALLBACKS_H
