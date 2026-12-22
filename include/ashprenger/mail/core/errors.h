// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The common base of the errors of the clients: every client has its own enum errc, its texts and the name of
// its category; the category itself is made here.
//

#ifndef ASHPRENGER_MAIL_CORE_ERRORS_H
#define ASHPRENGER_MAIL_CORE_ERRORS_H

#include <string>
#include <boost/system/error_code.hpp>

namespace ashprenger::mail {
    using error_code = boost::system::error_code;

    // A category for an enum Errc. The functions error_category_name(Errc) and error_text(Errc) are found next to
    // the enum (by argument-dependent lookup).
    template <typename Errc>
    class basic_error_category final : public boost::system::error_category {
    public:
        [[nodiscard]] const char* name() const noexcept override { return error_category_name(Errc{}); }
        [[nodiscard]] std::string message(const int value) const override { return error_text(static_cast<Errc>(value)); }
    };

    template <typename Errc>
    const boost::system::error_category& category_of() {
        static const basic_error_category<Errc> category;
        return category;
    }
}

#endif //ASHPRENGER_MAIL_CORE_ERRORS_H
