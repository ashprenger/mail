// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Tests of the synchronous IMAP Domain wrapper: concurrent calls and reentrancy protection.

#include "live_test_support.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>

namespace live_imap_test {
    void add_sync_tests(suite& s, state& st) {
        s.add("local: sync_domain concurrent calls from several threads", [&](const done_t& done) {
            if (!need(done, st.local, "only with the local server")) return;
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                imap::sync_domain::connection connection(st.host, st.port, opts);
                connection.connect(st.user, st.password);
                connection.native()->auto_idle(false);   // keep the fake server free for parallel sessions
                const auto folder = connection.open_folder("INBOX");

                imap::domain::search_query query;
                query.criteria = imap::search_criteria::all();
                std::atomic<int> failures {0};
                std::vector<std::thread> workers;
                workers.reserve(4);
                for (int worker = 0; worker < 4; ++worker) {
                    workers.emplace_back([&] {
                        try {
                            for (int step = 0; step < 3; ++step) {
                                const auto status = connection.refresh_status("INBOX");
                                if (!status.uid_validity) ++failures;
                                const auto found = connection.search(folder, query);
                                if (found.uids.empty()) ++failures;
                            }
                        } catch (...) {
                            ++failures;
                        }
                    });
                }
                for (auto& worker : workers) worker.join();
                if (failures != 0)
                    return done(fail("concurrent calls failed: " + std::to_string(failures.load())));
                done(pass("4 threads x 6 blocking calls"));
            } catch (const std::exception& e) {
                done(fail(std::string("concurrent sync_domain threw: ") + e.what()));
            }
        });

        s.add("local: sync_domain rejects a call from a worker callback", [&](const done_t& done) {
            if (!need(done, st.local, "only with the local server")) return;
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                imap::sync_domain::connection connection(st.host, st.port, opts);
                connection.connect(st.user, st.password);
                connection.native()->auto_idle(false);
                connection.open_folder("INBOX");

                imap::domain::notify_options notify_opts;
                notify_opts.watch_selected = true;
                notify_opts.flags_changed = true;

                std::mutex mutex;
                std::condition_variable changed;
                std::atomic<bool> rejected {false};
                auto handle = connection.notify(notify_opts, [&](const imap::domain::notification_event& event) {
                    if (event.type != imap::domain::notification_event::kind::flags_changed) return;
                    try {
                        (void)connection.connected();
                    } catch (const std::system_error& error) {
                        if (error.code() == make_error_code(imap::errc::invalid_argument)) {
                            rejected = true;
                            changed.notify_all();
                        }
                    }
                });
                if (!handle || !handle->active()) return done(fail("notify handle is not active"));

                // Trigger a NOTIFY FETCH event through the underlying connection without blocking its worker.
                auto trigger_done = std::make_shared<std::promise<void>>();
                const auto trigger_future = trigger_done->get_future();
                imap::command::status(connection.native(), "fake-notify-flag", {imap::status_item::messages},
                    imap::status_lambda_t([trigger_done](const imap::error_code&, const std::string&) {
                        try { trigger_done->set_value(); } catch (...) {}
                    }));
                trigger_future.wait();
                {
                    std::unique_lock lock(mutex);
                    changed.wait_for(lock, std::chrono::seconds(2), [&] { return rejected.load(); });
                }
                handle->reset();
                if (!rejected) return done(fail("a synchronous call from the worker thread was not rejected"));
                done(pass("worker-thread call threw invalid_argument"));
            } catch (const std::exception& e) {
                done(fail(std::string("sync_domain reentrancy test threw: ") + e.what()));
            }
        });
    }
}
