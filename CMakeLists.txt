# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
cmake_minimum_required(VERSION 3.21)
# The version is also in include/ashprenger/mail/version.h and CHANGELOG.md
project(mail VERSION 0.1.0 LANGUAGES CXX)

# Boost is found by its own BoostConfig.cmake (the module FindBoost is removed from new CMake)
if (POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# CI turns it on: every warning stops the build
option(MAIL_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
# Sanitizers for the checks of CI: "address,undefined" or "thread" (GCC and Clang)
set(MAIL_SANITIZE "" CACHE STRING "Sanitizers to build with, e.g. address,undefined or thread")
option(MAIL_BUILD_TESTS "Build the program of the live tests (mail)" ${PROJECT_IS_TOP_LEVEL})
option(MAIL_BUILD_EXAMPLES "Build the usage examples" OFF)

find_package(Boost REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Iconv REQUIRED)
find_package(ZLIB REQUIRED)

# The System library: installed (find_package) or next to this folder
if (NOT TARGET ashprenger::streams)
    find_package(ashprenger 0.1 CONFIG QUIET)
    if (NOT ashprenger_FOUND)
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../system" "${CMAKE_CURRENT_BINARY_DIR}/system_build")
    endif()
endif()

if (MAIL_SANITIZE)
    add_compile_options(-fsanitize=${MAIL_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${MAIL_SANITIZE})
endif()

# The warnings of the code of the project (not of Boost and OpenSSL: they are included as system headers)
function(mail_warnings target)
    if (MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
        if (MAIL_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
        if (MAIL_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# The public headers are in include/ashprenger/mail: the user includes <ashprenger/mail/imap.h> and
# <ashprenger/mail/smtp.h>. The protocols (the lexer, the queue of the commands, the streams, MIME) stay in src.
set(MAIL_PUBLIC_INCLUDE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>" "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

# What the protocols share: the callbacks, the errors, the objects, the log, SASL and the message module
# (MIME, the message that the user sends and reads: not a part of any protocol)
add_library(mail_core STATIC
        src/core/log.cpp
        src/core/sasl.cpp
        src/message/mime.cpp
        src/message/message.cpp
        src/message/parser.cpp
        src/message/raw.cpp

        src/core/async_runner.h
        src/core/invoke.h
        src/core/logger.h
        src/core/sync_call.h
        src/core/sasl.h
        src/message/message_access.h
        src/message/mime.h
        src/message/render.h
)
target_include_directories(mail_core
        PUBLIC ${MAIL_PUBLIC_INCLUDE}
        PRIVATE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/core>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/message>"
)
target_link_libraries(mail_core PUBLIC Boost::boost ashprenger::json PRIVATE Iconv::Iconv OpenSSL::Crypto)
mail_warnings(mail_core)
add_library(ashprenger::mail_core ALIAS mail_core)

# The IMAP client
add_library(imap_client STATIC
        src/imap/auth.cpp
        src/imap/command.cpp
        src/imap/domain.cpp
        src/imap/sync_domain.cpp
        src/imap/command_append.cpp
        src/imap/command_fetch.cpp
        src/imap/command_mailbox.cpp
        src/imap/command_notify.cpp
        src/imap/command_search.cpp
        src/imap/compress_stream.cpp
        src/imap/connection.cpp
        src/imap/folder.cpp
        src/imap/lexis.cpp
        src/imap/objects_extensions.cpp
        src/imap/objects_factory.cpp
        src/imap/objects_folder.cpp
        src/imap/objects_message.cpp
        src/imap/objects_search.cpp
        src/imap/request.cpp
        src/imap/search_criteria.cpp
        src/imap/session.cpp

        src/imap/access.h
        src/imap/callback_list.h
        src/imap/command_internal.h
        src/imap/compress_stream.h
        src/imap/auth.h
        src/imap/keywords.h
        src/imap/lexis.h
        src/imap/objects_internal.h
        src/imap/request.h
        src/imap/session.h
)
target_include_directories(imap_client
        PUBLIC ${MAIL_PUBLIC_INCLUDE}
        PRIVATE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/imap>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/core>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/message>"
)
target_link_libraries(imap_client PUBLIC mail_core PRIVATE ashprenger::streams ashprenger::timed ZLIB::ZLIB)
mail_warnings(imap_client)
add_library(ashprenger::imap_client ALIAS imap_client)

# The SMTP client
add_library(smtp_client STATIC
        src/smtp/command.cpp
        src/smtp/connection.cpp
        src/smtp/domain.cpp
        src/smtp/sync_domain.cpp
        src/smtp/objects.cpp
        src/smtp/outbox.cpp
        src/smtp/session.cpp

        src/smtp/access.h
        src/smtp/reply.h
        src/smtp/session.h
)
target_include_directories(smtp_client
        PUBLIC ${MAIL_PUBLIC_INCLUDE}
        PRIVATE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/smtp>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/core>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/message>"
)
target_link_libraries(smtp_client PUBLIC mail_core PRIVATE ashprenger::streams ashprenger::timed)
mail_warnings(smtp_client)
add_library(ashprenger::smtp_client ALIAS smtp_client)

# The program runs the live tests of the clients against a real server (see tests/live_main.cpp and the tests folder).
# It uses only the public headers, as any program of a user does.
if (MAIL_BUILD_TESTS)
    add_executable(mail tests/live_main.cpp
            tests/framework.h
            tests/live_test.cpp tests/live_test.h tests/live_test_support.h
            tests/live_test_session_folder.cpp tests/live_test_search_fetch.cpp tests/live_test_mailbox_changes.cpp
            tests/live_test_append.cpp tests/live_test_extensions.cpp tests/live_test_cleanup.cpp tests/live_test_local.cpp
            tests/live_test_sync.cpp
            tests/smtp_live_test.cpp tests/smtp_live_test.h)
    target_link_libraries(mail PRIVATE imap_client smtp_client)
    mail_warnings(mail)

    # The tests that need no server (CTest): the lexer of IMAP on recorded answers
    enable_testing()
    add_executable(lexis_test tests/lexis_test.cpp)
    target_include_directories(lexis_test PRIVATE src/imap src/core src/message)
    target_link_libraries(lexis_test PRIVATE imap_client)
    mail_warnings(lexis_test)
    add_test(NAME imap_lexis COMMAND lexis_test)
    add_executable(smtp_render_test tests/smtp_render_test.cpp)
    target_include_directories(smtp_render_test PRIVATE src/smtp src/core src/message)
    target_link_libraries(smtp_render_test PRIVATE smtp_client)
    mail_warnings(smtp_render_test)
    add_test(NAME smtp_render COMMAND smtp_render_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/smtp)
    # The checks of the SMTP client that need no server: the reserved headers of a message and AUTH without encryption
    add_executable(smtp_message_test tests/smtp_message_test.cpp)
    target_include_directories(smtp_message_test PRIVATE src/smtp src/core src/message)
    target_link_libraries(smtp_message_test PRIVATE smtp_client)
    mail_warnings(smtp_message_test)
    add_test(NAME smtp_message COMMAND smtp_message_test)
    add_executable(message_test tests/message_test.cpp)
    target_link_libraries(message_test PRIVATE mail_core)
    mail_warnings(message_test)
    add_test(NAME message_parse COMMAND message_test)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if (Python3_FOUND)
        add_test(NAME smtp_render_python COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/check_golden_messages.py
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/smtp)
    endif()
endif()

if (MAIL_BUILD_EXAMPLES)
    foreach(example message imap_async imap_sync smtp_async smtp_sync)
        add_executable(mail_example_${example} examples/${example}.cpp)
        if (example STREQUAL "message")
            target_link_libraries(mail_example_${example} PRIVATE mail_core)
        elseif (example MATCHES "^imap_")
            target_link_libraries(mail_example_${example} PRIVATE imap_client Boost::boost)
        else()
            target_link_libraries(mail_example_${example} PRIVATE smtp_client Boost::boost)
        endif()
        mail_warnings(mail_example_${example})
    endforeach()
endif()

# Installation: find_package(mail) gives ashprenger::imap_client, ashprenger::smtp_client and ashprenger::mail_core
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS mail_core imap_client smtp_client EXPORT mailTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT mailTargets NAMESPACE ashprenger:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mail)
configure_package_config_file(cmake/mailConfig.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/mailConfig.cmake"
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mail)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/mailConfigVersion.cmake" COMPATIBILITY SameMinorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/mailConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/mailConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mail)
install(FILES LICENSE README.md CHANGELOG.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
