// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// The small framework of the live tests: the tests run one after another, each one reports PASS, FAIL or SKIP.

#ifndef ASHPRENGER_MAIL_TESTS_FRAMEWORK_H
#define ASHPRENGER_MAIL_TESTS_FRAMEWORK_H

#include <algorithm>
#include <chrono>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <boost/asio.hpp>

namespace live {
    namespace asio = boost::asio;

    struct outcome {
        enum class kind { pass, fail, skip } result;
        std::string note;
    };
    inline outcome pass(std::string note = {}) { return {outcome::kind::pass, std::move(note)}; }
    inline outcome fail(std::string note) { return {outcome::kind::fail, std::move(note)}; }
    inline outcome skip(std::string note) { return {outcome::kind::skip, std::move(note)}; }

    using done_t = std::function<void(const outcome&)>;

    class suite {
        struct test_case {
            std::string name;
            std::function<void(const done_t&)> body;
            int seconds;
        };

        asio::io_context& io_;
        std::string filter_;
        std::vector<std::string> always_;       // the tests that run in spite of the filter
        std::vector<test_case> tests_;
        std::size_t index_ {0};
        int passed_ {0}, failed_ {0}, skipped_ {0};
        std::mutex mutex_;

        void next() {
            while (index_ < tests_.size() && !filter_.empty() && tests_[index_].name.find(filter_) == std::string::npos
                && std::find(always_.begin(), always_.end(), tests_[index_].name) == always_.end())
                ++index_;      // the tests that make the connection are needed by every test
            if (index_ == tests_.size()) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    std::cout << "\n" << passed_ << " passed, " << failed_ << " failed, " << skipped_ << " skipped\n";
                }
                io_.stop();
                return;
            }

            const auto& test = tests_[index_++];
            const auto finished = std::make_shared<bool>(false);
            const auto timer = std::make_shared<asio::steady_timer>(io_);
            const auto name = test.name;
            const done_t done = [this, finished, timer, name](const outcome& result) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (*finished) return;      // the test has been finished by the time-out
                    *finished = true;
                    timer->cancel();
                    const char* label = result.result == outcome::kind::pass ? "PASS" : result.result == outcome::kind::fail ? "FAIL" : "SKIP";
                    (result.result == outcome::kind::pass ? passed_ : result.result == outcome::kind::fail ? failed_ : skipped_)++;
                    std::cout << std::left << label << "  " << std::setw(44) << name << (result.note.empty() ? "" : " " + result.note) << std::endl;
                }
                asio::post(io_, [this] { next(); });
            };
            timer->expires_after(std::chrono::seconds(test.seconds));
            const int seconds = test.seconds;
            timer->async_wait([done, seconds](const boost::system::error_code& ec) { if (!ec) done(fail("no answer in " + std::to_string(seconds) + " seconds")); });
            try {
                test.body(done);
            } catch (const std::exception& e) {
                done(fail(std::string("exception: ") + e.what()));
            }
        }

    public:
        suite(asio::io_context& io, std::string filter, std::vector<std::string> always) : io_(io), filter_(std::move(filter)), always_(std::move(always)) {}
        void add(std::string name, std::function<void(const done_t&)> body, const int seconds = 30) { tests_.push_back({std::move(name), std::move(body), seconds}); }
        void start() { asio::post(io_, [this] { next(); }); }
        [[nodiscard]] int failed() const { return failed_; }
    };


    inline bool need(const done_t& done, const bool condition, const char* why) {
        if (!condition) done(skip(why));
        return condition;
    }
}

#endif //ASHPRENGER_MAIL_TESTS_FRAMEWORK_H
