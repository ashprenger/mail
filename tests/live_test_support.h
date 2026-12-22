// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Shared state and helpers of the live IMAP tests (split by groups into tests/live_test_*.cpp)

#ifndef ASHPRENGER_MAIL_LIVE_TEST_SUPPORT_H
#define ASHPRENGER_MAIL_LIVE_TEST_SUPPORT_H

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <functional>
#include <boost/asio.hpp>

#include "live_test.h"
#include "framework.h"
#include <ashprenger/mail/imap.h>

namespace live_imap_test {
    using namespace live;
    using namespace ashprenger::mail;
    namespace asio = boost::asio;
    using imap::errc;


    using namespace live;
    inline std::string describe(const imap::error_code& ec, const std::string& message) {
        return ec.message() + (message.empty() ? "" : " [" + message + "]");
    }

    // The callback that fails the test on an error and otherwise lets `check` decide
    using check_t = std::function<outcome(const std::shared_ptr<imap::object>&)>;
    inline imap::callback_t result_of(const done_t& done, check_t check = nullptr) {
        return imap::object_lambda_t([done, check = std::move(check)](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
            if (ec) return done(fail(describe(ec, message)));
            done(check ? check(obj) : pass());
        });
    }

    // The callback for a command that must be refused, with that error if it is told
    inline imap::callback_t error_of(const done_t& done, std::optional<errc> expected = std::nullopt) {
        return imap::object_lambda_t([done, expected](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>&) {
            if (!ec) return done(fail("the command has not been refused"));
            if (expected && ec != *expected) return done(fail("another error: " + describe(ec, message)));
            done(pass(ec.message()));
        });
    }

    template <typename T>
    std::shared_ptr<T> as(const std::shared_ptr<imap::object>& obj) { return std::dynamic_pointer_cast<T>(obj); }

    // ---------------------------------------------------------------- the state of the test
    struct state {
        std::string user, password;
        std::shared_ptr<imap::connection> conn;
        std::shared_ptr<imap::objects::capability> caps;
        std::shared_ptr<imap::objects::folder> inbox, work, other;
        std::string work_name, other_name;
        std::vector<uint64_t> uids;         // the UIDs of the messages of INBOX
        uint64_t work_uid {0};              // the copy of a message in the work folder
        bool logged_in {false};
        bool local {false};
        std::string host;
        uint16_t port {993};
        asio::io_context* io {nullptr};
        [[nodiscard]] asio::io_context& conn_io() const { return *io; }

        [[nodiscard]] bool supports(const std::string& name) const { return caps && caps->has(name); }
    };

    inline bool iequals(const std::string& a, const std::string& b) {
        return std::ranges::equal(a, b, [](const unsigned char x, const unsigned char y) { return std::tolower(x) == std::tolower(y); });
    }

    inline bool has_folder(const std::shared_ptr<imap::object>& obj, const std::string& name) {
        const auto list = as<imap::folder_node>(obj);
        if (!list) return false;
        for (const auto& item : *list)
            if (item->mailbox()->name() == name || (iequals(item->mailbox()->name(), name) && iequals(name, "INBOX")))
                return true;
        return false;
    }

    inline std::size_t found_size(const std::shared_ptr<imap::object>& obj) {
        const auto result = as<imap::found>(obj);
        return result ? result->size() : static_cast<std::size_t>(-1);
    }

    inline std::vector<uint64_t> found_numbers(const std::shared_ptr<imap::object>& obj) {
        std::vector<uint64_t> numbers;
        if (const auto result = as<imap::found>(obj))
            for (const auto number : *result) numbers.push_back(number);
        return numbers;
    }

    using sc = imap::search_criteria;

    // The tests of tests/tools/fake_imap_server.py: its folders "fake-..." make it do what a real server does
    // rarely (see the server)


    void add_local_tests(suite& s, state& st);
    void add_sync_tests(suite& s, state& st);
    void add_session_folder_tests(suite& s, state& st);
    void add_search_fetch_tests(suite& s, state& st);
    void add_mailbox_changes_tests(suite& s, state& st);
    void add_append_tests(suite& s, state& st);
    void add_extension_tests(suite& s, state& st);
    void add_cleanup_tests(suite& s, state& st);
}

#endif //ASHPRENGER_MAIL_LIVE_TEST_SUPPORT_H
