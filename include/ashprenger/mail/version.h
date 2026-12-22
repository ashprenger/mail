// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The version of the library (the same as project(... VERSION) in CMakeLists.txt and CHANGELOG.md)
//

#ifndef ASHPRENGER_MAIL_VERSION_H
#define ASHPRENGER_MAIL_VERSION_H

#define ASHPRENGER_MAIL_VERSION_MAJOR 0
#define ASHPRENGER_MAIL_VERSION_MINOR 1
#define ASHPRENGER_MAIL_VERSION_PATCH 0
#define ASHPRENGER_MAIL_VERSION "0.1.0"

namespace ashprenger::mail {
    inline constexpr const char* version = ASHPRENGER_MAIL_VERSION;
}

#endif //ASHPRENGER_MAIL_VERSION_H
