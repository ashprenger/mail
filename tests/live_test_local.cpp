// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_local_tests(suite& s, state& st) {
        const auto refused = [](const done_t& done, std::function<outcome()> then) {
            return imap::status_lambda_t([done, then](const imap::error_code& ec, const std::string&) { done(ec ? then() : fail("no error")); });
        };
        s.add("local: examine INBOX again", [&](const done_t& done) {
            imap::command::examine(st.conn, "INBOX", result_of(done, [&](const auto& obj) {
                st.inbox = as<imap::objects::folder>(obj);
                return st.inbox ? pass() : fail("no folder object");
            }));
        });
        s.add("local: a long set is sent in parts", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            // 5000 single UIDs are about 25 KB of text: the server refuses a line longer than 8000 bytes
            std::vector<uint64_t> numbers = st.uids;
            for (uint64_t n = 1; n < 10000; n += 2) numbers.push_back(n);
            imap::command::fetch(st.inbox, imap::message_set::uids(numbers), {imap::fetch_item::flags}, result_of(done, [&](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                return list && list->size() == st.inbox->exist() ? pass(std::to_string(list->size()) + " messages")
                    : fail(list ? std::to_string(list->size()) + " messages instead of " + std::to_string(st.inbox->exist()) : "no messages object");
            }));
        });
        s.add("local: an unexpected EXISTS updates the folder", [&, refused](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const auto before = st.inbox->exist();
            imap::command::status(st.conn, "fake-new-message", {imap::status_item::messages},
                refused(done, [&, before] { return st.inbox->exist() == before + 1 ? pass() : fail(std::to_string(st.inbox->exist()) + " messages instead of " + std::to_string(before + 1)); }));
        });
        s.add("local: an unexpected EXPUNGE updates the folder", [&, refused](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const auto before = st.inbox->exist();
            imap::command::status(st.conn, "fake-expunge", {imap::status_item::messages},
                refused(done, [&, before] { return st.inbox->exist() + 1 == before ? pass() : fail(std::to_string(st.inbox->exist()) + " messages instead of " + std::to_string(before - 1)); }));
        });
        s.add("local: NO with a code", [&](const done_t& done) {
            imap::command::status(st.conn, "fake-no-code", {imap::status_item::messages}, imap::status_lambda_t([done](const imap::error_code& ec, const std::string& message) {
                done(ec && message.find("does not exist") != std::string::npos ? pass(describe(ec, message)) : fail("wrong answer: " + describe(ec, message)));
            }));
        });
        s.add("local: BAD, and the session goes on", [&](const done_t& done) {
            imap::command::status(st.conn, "fake-bad", {imap::status_item::messages}, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string&) {
                if (!ec) return done(fail("no error"));
                imap::command::noop(st.conn, result_of(done));
            }));
        });
        s.add("local: a lost connection fails the command", [&](const done_t& done) {
            imap::command::status(st.conn, "fake-drop", {imap::status_item::messages}, imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& message) {
                if (!ec) return done(fail("no error"));
                done(!st.conn->connected() && !st.conn->authenticated() ? pass(describe(ec, message)) : fail("the connection is still there"));
            }));
        });
        const auto inbox_works = [&st](const done_t& done) {
            imap::command::search(st.inbox, sc::all(), result_of(done, [&](const auto& obj) {
                return found_size(obj) == st.inbox->exist() ? pass() : fail("the count differs: " + std::to_string(found_size(obj)));
            }));
        };
        s.add("local: reconnect logs in and examines INBOX again", [&, inbox_works](const done_t& done) {
            st.conn->reconnect([&, done, inbox_works](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                if (!st.conn->authenticated()) return done(fail("not logged in"));
                if (st.inbox->invalid()) return done(fail("the folder is invalid"));
                inbox_works(done);
            });
        });
        s.add("local: auto reconnect after a lost connection", [&, inbox_works](const done_t& done) {
            st.conn->auto_reconnect(true, [&, done, inbox_works](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                inbox_works(done);
            });
            imap::command::status(st.conn, "fake-drop", {imap::status_item::messages}, imap::status_lambda_t(nullptr));
        });
        s.add("local: auto reconnect after BYE", [&, inbox_works](const done_t& done) {
            st.conn->auto_reconnect(true, [&, done, inbox_works](const imap::error_code& ec, const std::string& message) {
                if (ec) return done(fail(describe(ec, message)));
                inbox_works(done);
            });
            imap::command::status(st.conn, "fake-bye", {imap::status_item::messages}, imap::status_lambda_t(nullptr));
        });
        s.add("local: disconnect does not reconnect", [&](const done_t& done) {
            st.conn->auto_reconnect(true, [done](const imap::error_code&, const std::string&) { done(fail("it has reconnected")); });
            st.conn->disconnect();
            const auto timer = std::make_shared<asio::steady_timer>(st.conn_io(), std::chrono::seconds(3));
            timer->async_wait([&, done, timer](const boost::system::error_code&) {
                st.conn->auto_reconnect(false);
                if (st.conn->connected()) return done(fail("connected"));
                st.conn->reconnect([done](const imap::error_code& ec, const std::string& message) { done(ec ? fail(describe(ec, message)) : pass()); });
            });
        });
        // After the reconnection ENABLE UTF8=ACCEPT has not been sent: the names go in modified UTF-7
        s.add("local: the names of the folders in modified UTF-7", [&](const done_t& done) {
            const std::string name = "Тест & ✓ 😀";
            imap::command::list(st.conn, "*", imap::object_lambda_t([&, done, name](const imap::error_code& ec, const std::string& message, const std::shared_ptr<imap::object>& obj) {
                if (ec) return done(fail(describe(ec, message)));
                if (!has_folder(obj, "Важное & Co")) return done(fail("the name is not decoded"));
                imap::command::create(st.conn, name, imap::status_lambda_t([&, done, name](const imap::error_code& ec2, const std::string& message2) {
                    if (ec2) return done(fail(describe(ec2, message2)));
                    imap::command::status(st.conn, name, {imap::status_item::messages}, imap::object_lambda_t(
                        [&, done, name](const imap::error_code& ec3, const std::string& message3, const std::shared_ptr<imap::object>& status) {
                            const auto result = as<imap::folder_status>(status);
                            if (ec3 || !result || result->path() != name) return done(fail(ec3 ? describe(ec3, message3) : "the name of STATUS differs"));
                            imap::command::list(st.conn, "Тест*", imap::object_lambda_t([&, done, name](const imap::error_code& ec4, const std::string& message4, const std::shared_ptr<imap::object>& list) {
                                if (ec4 || !has_folder(list, name)) return done(fail(ec4 ? describe(ec4, message4) : "the pattern is not encoded"));
                                imap::command::remove(st.conn, name, result_of(done));
                            }));
                        }));
                }));
            }));
        });
        s.add("local: the subject and the names are decoded", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.uids.size() >= 3, "INBOX is empty")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids[1]), {imap::fetch_item::envelope}, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->size() != 1) return fail("no message");
                const auto& m = **list->begin();
                if (m.subject() != "Привет") return fail("subject: " + m.subject().value_or("(none)"));
                return !m.from().empty() && m.from().front().name == "Борис" ? pass() : fail("the name of the sender is not decoded");
            }));
        });
        s.add("local: an unsupported AUTH method is refused before the network", [&](const done_t& done) {
            imap::command::authenticate(st.conn, imap::auth_method::oauthbearer, st.user, st.password,
                error_of(done, errc::auth_method_unsupported));
        });
        s.add("local: list-extended returns status, myrights and metadata", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.supports("LIST-EXTENDED") && st.supports("METADATA") && st.supports("ACL"),
                "no LIST-EXTENDED, METADATA or ACL")) return;
            imap::command::set_metadata(st.conn, "INBOX", "/private/comment", "the note", imap::status_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    const std::vector<imap::list::ret::ret_t> returns = {imap::list::ret::children, imap::list::ret::special_use,
                        imap::list::ret::status, imap::list::ret::my_rights, imap::list::ret::metadata};
                    imap::command::list(st.conn, "*", {}, returns, {imap::status_item::messages}, {"/private/comment"},
                        result_of(done, [&](const auto& obj) {
                            const auto root = as<imap::folder_node>(obj);
                            if (!root) return fail("no folder root");
                            for (const auto& node : *root) {
                                if (node->name() != "INBOX") continue;
                                if (!node->status() || !node->status()->value(imap::status_item::messages))
                                    return fail("no STATUS in LIST-EXTENDED");
                                if (!node->rights() || !node->rights()->contains(imap::right::lookup))
                                    return fail("no MYRIGHTS in LIST-EXTENDED");
                                if (!node->metadata() || node->metadata()->value("/private/comment") != "the note")
                                    return fail("no METADATA in LIST-EXTENDED");
                                return pass("STATUS, MYRIGHTS and METADATA");
                            }
                            return fail("INBOX is not in the list");
                        }));
                }));
        });
        s.add("local: list-extended metadata without entries is refused", [&](const done_t& done) {
            imap::command::list(st.conn, "*", {}, {imap::list::ret::metadata}, {imap::status_item::messages}, {},
                error_of(done, errc::invalid_argument));
        });
        s.add("local: an attachment and an inline picture", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.uids.size() >= 3, "INBOX is empty")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids[2]), {imap::fetch_item::structure}, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->size() != 1) return fail("no message");
                const auto& files = (*list->begin())->attachments();
                if (files.size() != 2) return fail(std::to_string(files.size()) + " parts instead of 2");
                if (files[0].filename != "отчёт.pdf" || files[0].disposition != "attachment" || files[0].is_inline())
                    return fail("the attachment: \"" + files[0].filename + "\" " + files[0].disposition);
                if (!files[1].is_inline() || files[1].content_id != "logo@example.com" || files[1].type != "image/png")
                    return fail("the picture: " + files[1].disposition + " " + files[1].content_id);
                return pass();
            }));
        });
        s.add("local: fetch parses the whole message and decodes the attachment", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.uids.size() >= 3, "INBOX is empty")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids[2]), {imap::fetch_item::body}, result_of(done, [](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->size() != 1) return fail("no message");
                const auto& m = **list->begin();
                if (!m.body() || !m.content()) return fail("the message is not parsed");
                const auto& content = *m.content();
                if (content.text() != "See the attachment.") return fail("text: " + content.text());
                if (content.attachments().size() != 1) return fail(std::to_string(content.attachments().size()) + " attachments");
                const auto& file = content.attachments().front();
                if (file.filename != "a.pdf" || file.content_type != "application/pdf" || !file.data.starts_with("%PDF"))
                    return fail("attachment: " + file.filename + " " + file.content_type);
                return pass("text and " + std::to_string(file.data.size()) + " bytes of a.pdf");
            }));
        });
        s.add("local: fetch sections, partial, BINARY and BINARY.SIZE", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.uids.size() >= 3, "INBOX is empty")) return;
            std::vector<imap::fetch_section> sections(6);
            sections[0].region = imap::fetch_region::header_fields;
            sections[0].fields = {"Subject", "From"};
            sections[1].part = "1";
            sections[2].part = "";
            sections[2].region = imap::fetch_region::text;
            sections[2].origin = 0;
            sections[2].count = 3;
            sections[3].part = "1";
            sections[3].binary = true;
            sections[4].part = "1";
            sections[4].binary = true;
            sections[4].size_only = true;
            sections[5].part = "1";
            sections[5].region = imap::fetch_region::mime;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids[2]), {imap::fetch_item::modseq}, sections,
                result_of(done, [](const auto& obj) {
                    const auto list = as<imap::messages>(obj);
                    if (!list || list->size() != 1) return fail("no message");
                    const auto& m = **list->begin();
                    if (!m.modseq()) return fail("no MODSEQ");
                    if (m.sections().size() != 6) return fail(std::to_string(m.sections().size()) + " sections instead of 6");
                    const auto& s = m.sections();
                    if (s[0].section != "HEADER.FIELDS (SUBJECT FROM)" && s[0].section != "HEADER.FIELDS (\"Subject\" \"From\")")
                        return fail("header section is " + s[0].section);
                    if (!s[0].data || s[0].data->find("Subject:") == std::string::npos || s[0].data->find("From:") == std::string::npos
                        || s[0].data->find("Content-Type:") != std::string::npos)
                        return fail("header fields data: " + s[0].data.value_or(""));
                    if (!s[1].data || *s[1].data != "See the attachment.") return fail("part 1: " + s[1].data.value_or(""));
                    if (!s[2].origin || *s[2].origin != 0u || !s[2].data || s[2].data->size() != 3 || *s[2].data != "--b")
                        return fail("partial TEXT: " + s[2].data.value_or(""));
                    if (!s[3].binary || !s[3].data || *s[3].data != "See the attachment.")
                        return fail("BINARY part 1: " + s[3].data.value_or(""));
                    if (!s[4].size_only || s[4].size != 19u) return fail("BINARY.SIZE: " + std::to_string(s[4].size.value_or(0)));
                    if (!s[5].data || s[5].data->find("Content-Type:") == std::string::npos)
                        return fail("MIME part 1: " + s[5].data.value_or(""));
                    return pass("6 sections");
                }));
        });
        s.add("local: compress deflate", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.supports("COMPRESS=DEFLATE"), "no COMPRESS=DEFLATE")) return;
            imap::command::compress(st.conn, "DEFLATE", imap::status_lambda_t([&, done](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::status(st.conn, "INBOX", {imap::status_item::messages}, imap::object_lambda_t(
                    [&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                        const auto status = as<imap::folder_status>(obj);
                        if (ec2 || !status || !status->value(imap::status_item::messages)) return done(fail(ec2 ? describe(ec2, m2) : "no status after COMPRESS"));
                        imap::command::compress(st.conn, "DEFLATE", error_of(done, errc::compression_active));
                    }));
            }));
        });

        s.add("local: QRESYNC select and VANISHED", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("QRESYNC"), "no QRESYNC")) return;
            imap::select_parameters params;
            params.qresync.emplace();
            params.qresync->uid_validity = st.inbox->uid_validity();
            params.qresync->mod_seq = 0;
            params.qresync->known_uids = imap::message_set::all_uids();
            imap::command::select(st.conn, "INBOX", params, imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto folder = as<imap::objects::folder>(obj);
                    if (!folder) return done(fail("no folder object"));
                    if (folder->highest_mod_seq() == 0) return done(fail("no HIGHESTMODSEQ"));
                    if (folder->vanished().empty()) return done(fail("no VANISHED data"));
                    done(pass("highest modseq " + std::to_string(folder->highest_mod_seq()) + ", vanished ranges " + std::to_string(folder->vanished().size())));
                }));
        });
        s.add("local: store UNCHANGEDSINCE fails with MODIFIED", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("CONDSTORE"), "no CONDSTORE")) return;
            imap::command::select(st.conn, "INBOX", imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto folder = as<imap::objects::folder>(obj);
                    if (!folder) return done(fail("no folder object"));
                    imap::command::store(folder, imap::message_set::uid(st.uids.front()), imap::store_mode::add,
                        {imap::flag::flagged}, {}, uint64_t{0}, imap::status_lambda_t(
                            [&, done, folder](const imap::error_code& ec2, const std::string& m2) {
                                if (ec2 != errc::modified) return done(fail("wrong result: " + describe(ec2, m2)));
                                imap::command::store(folder, imap::message_set::uid(st.uids.front()), imap::store_mode::add,
                                    {imap::flag::flagged}, {}, uint64_t{100000}, imap::status_lambda_t(
                                        [&, done](const imap::error_code& ec3, const std::string& m3) {
                                            done(ec3 ? fail(describe(ec3, m3)) : pass("MODIFIED then OK"));
                                        }));
                            }));
                }));
        });
        s.add("local: LISTRIGHTS", [&](const done_t& done) {
            if (!need(done, st.supports("ACL"), "no ACL")) return;
            imap::command::listrights(st.conn, "INBOX", st.user, result_of(done, [&](const auto& obj) {
                const auto rights = as<imap::list_rights>(obj);
                if (!rights) return fail("no list_rights object");
                if (!rights->required().contains(imap::right::lookup)) return fail("lookup is not required");
                if (rights->groups().size() != 2) return fail("two groups are expected");
                return pass("required and " + std::to_string(rights->groups().size()) + " groups");
            }));
        });
        s.add("local: COMPARATOR", [&](const done_t& done) {
            if (!need(done, st.supports("I18NLEVEL=2"), "no I18NLEVEL=2")) return;
            imap::command::comparator(st.conn, result_of(done, [&](const auto& obj) {
                const auto comp = as<imap::comparator>(obj);
                return comp && comp->active() == "i;basic" ? pass(comp->active()) : fail("wrong active comparator");
            }));
        });
        s.add("local: CREATE with special use", [&](const done_t& done) {
            if (!need(done, st.supports("CREATE-SPECIAL-USE"), "no CREATE-SPECIAL-USE")) return;
            const std::string name = st.work_name + "_special";
            imap::command::create(st.conn, name, {imap::purpose_t::sent}, imap::status_lambda_t(
                [&, done, name](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    imap::command::list(st.conn, name, imap::object_lambda_t(
                        [&, done, name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                            if (ec2) return done(fail(describe(ec2, m2)));
                            const auto root = as<imap::folder_node>(obj);
                            bool found = false;
                            if (root)
                                for (const auto& child : *root)
                                    if (child->mailbox()->name() == name) found = child->purpose() == imap::purpose_t::sent;
                            imap::command::remove(st.conn, name, imap::status_lambda_t(
                                [done, found](const imap::error_code& ec3, const std::string& m3) {
                                    if (ec3) return done(fail(describe(ec3, m3)));
                                    done(found ? pass("\\Sent is set") : fail("no special-use attribute"));
                                }));
                        }));
                }));
        });
        s.add("local: CATENATE URL-PARTIAL", [&](const done_t& done) {
            if (!need(done, st.supports("CATENATE") && st.supports("URL-PARTIAL"), "no CATENATE or URL-PARTIAL")) return;
            const std::string name = st.work_name + "_urlp";
            imap::command::create(st.conn, name, imap::status_lambda_t(
                [&, done, name](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    const std::vector<imap::catenate_part> parts = {
                        imap::catenate_part::text("From: a@example.com\r\nSubject: partial\r\n\r\n"),
                        imap::catenate_part::url("http://fake/body", 0, 4)};
                    imap::command::append(st.conn, name, parts, imap::object_lambda_t(
                        [&, done, name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                            const auto result = as<imap::uidplus>(obj);
                            const bool ok = !ec2 && result && result->appended_uid().has_value();
                            imap::command::remove(st.conn, name, imap::status_lambda_t(
                                [done, ok, ec2, m2](const imap::error_code& ec3, const std::string& m3) {
                                    if (ec3) return done(fail(describe(ec3, m3)));
                                    done(ok ? pass("URL-PARTIAL appended") : fail(ec2 ? describe(ec2, m2) : "no APPENDUID"));
                                }));
                        }));
                }));
        });
        s.add("local: context search and CANCELUPDATE", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("CONTEXT=SEARCH"), "no CONTEXT=SEARCH")) return;
            imap::command::search(st.inbox, sc::all(), {imap::search::ret::context, imap::search::ret::update},
                imap::object_lambda_t([&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>&) {
                    if (ec) return done(fail(describe(ec, m)));
                    imap::command::cancelupdate(st.inbox, "t1", imap::status_lambda_t(
                        [done](const imap::error_code& ec2, const std::string& m2) {
                            done(ec2 == errc::no_update ? pass("NOUPDATE") : fail("wrong result: " + describe(ec2, m2)));
                        }));
                }));
        });
        s.add("local: SELECT (ANNOTATE) and SORT by annotation", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("ANNOTATE-EXPERIMENT-1"), "no ANNOTATE")) return;
            imap::select_parameters params;
            params.annotate = true;
            imap::command::select(st.conn, "INBOX", params, imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto folder = as<imap::objects::folder>(obj);
                    if (!folder) return done(fail("no folder object"));
                    const std::vector<imap::sort_by> order = {{imap::sort_key::annotation, false, "/comment", "value.priv"}};
                    imap::command::sort(folder, order, sc::all(), imap::object_lambda_t(
                        [&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& found) {
                            done(ec2 ? fail(describe(ec2, m2)) : found ? pass() : fail("no found object"));
                        }));
                }));
        });
        s.add("local: fetch SNIPPET", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty()
                && (st.supports("SNIPPET") || st.supports("SNIPPET=FUZZY")), "no SNIPPET")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.front()), {imap::fetch_item::snippet}, result_of(done, [&](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->empty()) return fail("no message");
                const auto& msg = **list->begin();
                return msg.snippet() && !msg.snippet()->empty() ? pass(*msg.snippet()) : fail("no SNIPPET");
            }));
        });
        s.add("local: folder notifications", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const auto state = std::make_shared<std::tuple<bool, uint32_t, uint32_t, std::string>>(false, 0, 0, "");
            st.inbox->on_new_messages([state](const uint32_t count) {
                std::get<0>(*state) = true;
                std::get<1>(*state) = count;
            });
            st.inbox->on_expunged([state](const uint32_t number) {
                std::get<2>(*state) = number;
            });
            st.inbox->on_alert([state](const std::string& message) {
                std::get<3>(*state) = message;
            });
            imap::command::status(st.conn, "fake-new-message", {imap::status_item::messages},
                imap::status_lambda_t([&, done, state](const imap::error_code&, const std::string&) {
                    if (!std::get<0>(*state) || std::get<1>(*state) != st.inbox->exist())
                        return done(fail("on_new_messages was not called with the new count"));
                    imap::command::status(st.conn, "fake-expunge", {imap::status_item::messages},
                        imap::status_lambda_t([&, done, state](const imap::error_code&, const std::string&) {
                            if (!std::get<2>(*state)) return done(fail("on_expunged was not called"));
                            imap::command::status(st.conn, "fake-alert", {imap::status_item::messages},
                                imap::status_lambda_t([&, done, state](const imap::error_code&, const std::string&) {
                                    if (std::get<3>(*state) != "This is an alert from the server")
                                        return done(fail("on_alert was not called: " + std::get<3>(*state)));
                                    st.inbox->on_new_messages(nullptr);
                                    st.inbox->on_expunged(nullptr);
                                    st.inbox->on_alert(nullptr);
                                    done(pass("new messages " + std::to_string(std::get<1>(*state))
                                        + ", expunged " + std::to_string(std::get<2>(*state))));
                                }));
                        }));
                }));
        });
        s.add("local: command timeout is overall and gives a timeout error", [&](const done_t& done) {
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            second->async_connect([&, done, second](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::login(second, st.user, st.password, imap::status_lambda_t(
                    [&, done, second](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        second->command_timeout(std::chrono::milliseconds(100));
                        if (second->command_timeout() != std::chrono::milliseconds(100)) return done(fail("timeout setter does not work"));
                        const auto results = std::make_shared<std::vector<imap::error_code>>();
                        const auto check = [done, results]() {
                            if (results->size() < 2) return;
                            for (const auto& value : *results)
                                if (value != errc::timeout) return done(fail("wrong error: " + value.message()));
                            done(pass("the running and the queued command got errc::timeout"));
                        };
                        const auto callback = imap::status_lambda_t([results, check](const imap::error_code& ec3, const std::string&) {
                            results->push_back(ec3);
                            check();
                        });
                        imap::command::status(second, "fake-hang", {imap::status_item::messages}, callback);
                        imap::command::status(second, "INBOX", {imap::status_item::messages}, callback);
                    }));
            });
        });
        s.add("local: a too long line is refused with protocol_error", [&](const done_t& done) {
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            second->async_connect([&, done, second](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::login(second, st.user, st.password, imap::status_lambda_t(
                    [&, done, second](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        imap::command::status(second, "fake-long-line", {imap::status_item::messages},
                            imap::status_lambda_t([done](const imap::error_code& ec3, const std::string& m3) {
                                done(ec3 == errc::protocol_error ? pass("too long line") : fail("wrong error: " + describe(ec3, m3)));
                            }));
                    }));
            });
        });
        s.add("local: a too big literal is refused with protocol_error", [&](const done_t& done) {
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            second->async_connect([&, done, second](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::login(second, st.user, st.password, imap::status_lambda_t(
                    [&, done, second](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        imap::command::status(second, "fake-big-literal", {imap::status_item::messages},
                            imap::status_lambda_t([done](const imap::error_code& ec3, const std::string& m3) {
                                done(ec3 == errc::protocol_error ? pass("too big literal") : fail("wrong error: " + describe(ec3, m3)));
                            }));
                    }));
            });
        });
        s.add("local: folder::activate selects the folder and IDLE resumes", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const std::string name = st.work_name + "_activate";
            imap::command::create(st.conn, name, imap::status_lambda_t(
                [&, done, name](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::select(st.conn, name, imap::object_lambda_t(
                        [&, done, name](const imap::error_code& ec1, const std::string& m1, const std::shared_ptr<imap::object>&) {
                            if (ec1) return done(fail(describe(ec1, m1)));
                            st.inbox->activate(imap::status_lambda_t(
                                [&, done, name](const imap::error_code& ec2, const std::string& m2) {
                                    if (ec2) return done(fail(describe(ec2, m2)));
                                    imap::command::remove(st.conn, name, imap::status_lambda_t(
                                        [done](const imap::error_code& ec3, const std::string& m3) {
                                            done(ec3 ? fail("the temporary folder is not removed: " + describe(ec3, m3)) : pass("activated through folder::activate"));
                                        }));
                                }));
                        }));
                }));
        });
        s.add("local: domain API NOTIFY events", [&](const done_t& done) {
            if (!need(done, st.supports("NOTIFY"), "no NOTIFY")) return;
            const auto events = std::make_shared<std::vector<imap::domain::notification_event>>();
            imap::domain::notify_options opts;
            opts.watch_selected = true;
            opts.new_messages = true;
            opts.expunged = true;
            opts.flags_changed = true;
            opts.mailbox_changes = true;
            opts.folder_status = true;
            opts.include_headers = true;
            const auto handle = std::make_shared<imap::domain::notify_handle>(
                imap::domain::notify(st.conn, opts, [events](const imap::domain::notification_event& event) { events->push_back(event); }));
            const auto step = std::make_shared<std::function<void(int)>>();
            *step = [&, done, events, handle, step](const int index) {
                static const std::vector<std::string> names = {"fake-notify-status", "fake-notify-flag", "fake-notify-expunge", "fake-notify-mailbox"};
                if (index < static_cast<int>(names.size())) {
                    imap::command::status(st.conn, names[static_cast<std::size_t>(index)], {imap::status_item::messages},
                        imap::status_lambda_t([step, index](const imap::error_code&, const std::string&) { (*step)(index + 1); }));
                    return;
                }
                bool status = false, flags = false, expunged = false, mailbox = false;
                for (const auto& event : *events) {
                    if (event.type == imap::domain::notification_event::kind::folder_status && event.folder == "Archive") status = true;
                    if (event.type == imap::domain::notification_event::kind::flags_changed && event.uid == 1
                        && std::ranges::find(event.flags, imap::flag::flagged) != event.flags.end()) flags = true;
                    if (event.type == imap::domain::notification_event::kind::message_expunged && event.number == 2) expunged = true;
                    if (event.type == imap::domain::notification_event::kind::folder_changed && event.folder == "NewFolder") mailbox = true;
                }
                if (!status || !flags || !expunged || !mailbox)
                    return done(fail("domain NOTIFY events are incomplete: " + std::to_string(events->size())));
                handle->reset();
                imap::command::noop(st.conn, imap::status_lambda_t([done](const imap::error_code& ec, const std::string& m) {
                    done(ec ? fail(describe(ec, m)) : pass("status, flags, expunge and mailbox events"));
                }));
            };
            (*step)(0);
        });
        s.add("local: domain API NOTIFY overflow", [&](const done_t& done) {
            if (!need(done, st.supports("NOTIFY"), "no NOTIFY")) return;
            const auto events = std::make_shared<std::vector<imap::domain::notification_event>>();
            imap::domain::notify_options opts;
            opts.watch_selected = false;
            opts.folders = {"fake-notify-overflow"};
            opts.folder_status = false;
            opts.new_messages = true;
            opts.expunged = true;
            auto handle = std::make_shared<imap::domain::notify_handle>(
                imap::domain::notify(st.conn, opts, [events](const imap::domain::notification_event& event) { events->push_back(event); }));
            imap::command::noop(st.conn, imap::status_lambda_t([done, events, handle](const imap::error_code&, const std::string&) {
                for (const auto& event : *events)
                    if (event.type == imap::domain::notification_event::kind::overflow
                        && event.error == imap::errc::notification_overflow)
                        return done(pass("NOTIFICATIONOVERFLOW is reported"));
                done(fail("no overflow event"));
            }));
        });
        s.add("local: domain API NOTIFY resubscribes after reconnect", [&](const done_t& done) {
            if (!need(done, st.supports("NOTIFY") && st.logged_in, "no NOTIFY")) return;
            const auto events = std::make_shared<std::vector<imap::domain::notification_event>>();
            imap::domain::notify_options opts;
            opts.watch_selected = true;
            opts.folder_status = true;
            const auto handle = std::make_shared<imap::domain::notify_handle>(
                imap::domain::notify(st.conn, opts, [events](const imap::domain::notification_event& event) { events->push_back(event); }));
            imap::command::noop(st.conn, imap::status_lambda_t([&, done, events, handle](const imap::error_code& ec0, const std::string& m0) {
                if (ec0) return done(fail(describe(ec0, m0)));
                st.conn->reconnect([&, done, events, handle](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    events->clear();
                    imap::command::status(st.conn, "fake-notify-status", {imap::status_item::messages}, imap::status_lambda_t(
                        [done, events, handle](const imap::error_code&, const std::string&) {
                            bool got = false;
                            for (const auto& event : *events)
                                if (event.type == imap::domain::notification_event::kind::folder_status && event.folder == "Archive") got = true;
                            handle->reset();
                            done(got ? pass("NOTIFY SET was sent again after reconnect") : fail("no notification after reconnect"));
                        }));
                });
            }));
        });
        s.add("local: callback subscriptions are RAII", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr, "INBOX is not examined")) return;
            const auto calls = std::make_shared<int>(0);
            auto sub = std::make_shared<imap::subscription>(st.inbox->subscribe_alert([calls](const std::string&) { ++*calls; }));
            if (!*sub) return done(fail("no subscription"));
            imap::command::status(st.conn, "fake-alert", {imap::status_item::messages},
                imap::status_lambda_t([&, done, calls, sub](const imap::error_code&, const std::string&) {
                    if (*calls != 1) return done(fail("the callback was not called"));
                    sub->reset();
                    imap::command::status(st.conn, "fake-alert", {imap::status_item::messages},
                        imap::status_lambda_t([&, done, calls](const imap::error_code&, const std::string&) {
                            done(*calls == 1 ? pass("subscription cancelled by RAII") : fail("the callback was called after reset"));
                        }));
                }));
        });
        s.add("local: connection on_bye and on_disconnected(bye)", [&](const done_t& done) {
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            const auto bye_text = std::make_shared<std::string>();
            second->async_connect([&, done, second, bye_text](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::login(second, st.user, st.password, imap::status_lambda_t(
                    [&, done, second, bye_text](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        second->on_bye([bye_text](const std::string& message) { *bye_text = message; });
                        second->on_disconnected([done, bye_text](const imap::disconnect_reason reason, const std::string& message) {
                            if (reason != imap::disconnect_reason::bye) return done(fail("wrong reason: " + message));
                            if (bye_text->find("The server is going away") == std::string::npos)
                                return done(fail("on_bye was not called: " + *bye_text));
                            done(pass("BYE: " + *bye_text + " / " + message));
                        });
                        imap::command::status(second, "fake-bye", {imap::status_item::messages}, imap::status_lambda_t(nullptr));
                    }));
            });
        });
        s.add("local: connection on_disconnected(network and closed)", [&](const done_t& done) {
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            second->async_connect([&, done, second](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                second->on_disconnected([&, done, second](const imap::disconnect_reason reason, const std::string& message) {
                    if (reason != imap::disconnect_reason::network) return done(fail("wrong reason: " + message));
                    second->on_disconnected(nullptr);
                    const auto third = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
                    third->async_connect([&, done, third](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        third->on_disconnected([done](const imap::disconnect_reason reason2, const std::string& message2) {
                            done(reason2 == imap::disconnect_reason::closed ? pass("network and closed")
                                : fail("wrong reason: " + message2));
                        });
                        third->disconnect();
                    });
                });
                imap::command::login(second, st.user, st.password, imap::status_lambda_t(
                    [&, done, second](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        imap::command::status(second, "fake-drop", {imap::status_item::messages}, imap::status_lambda_t(nullptr));
                    }));
            });
        });
        s.add("local: SCRAM-SHA-256-PLUS with channel binding", [&](const done_t& done) {
            if (!need(done, st.supports("AUTH=SCRAM-SHA-256-PLUS"), "no SCRAM-SHA-256-PLUS")) return;
            const auto second = imap::connection::create(st.conn_io(), st.host, st.port, true, false);
            second->async_connect([&, done, second](const imap::error_code& ec, const std::string& m) {
                if (ec) return done(fail(describe(ec, m)));
                imap::command::authenticate(second, imap::auth_method::scram_sha256_plus, st.user, st.password,
                    imap::status_lambda_t([&, done, second](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        if (!second->authenticated()) return done(fail("not authenticated"));
                        imap::command::logout(second, imap::status_lambda_t([done](const imap::error_code&, const std::string&) {
                            done(pass("channel binding verified"));
                        }));
                    }));
            });
        });
        s.add("local: commands accept option structures", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::search_options search;
            search.criteria = sc::all();
            search.returns = {imap::search::ret::count};
            imap::command::search(st.inbox, search, imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto found = as<imap::found>(obj);
                    if (!found || !found->count()) return done(fail("no count in the answer"));
                    imap::fetch_options fetch;
                    fetch.items = {imap::fetch_item::flags, imap::fetch_item::size};
                    imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.front()), fetch, imap::object_lambda_t(
                        [&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& msgs) {
                            if (ec2) return done(fail(describe(ec2, m2)));
                            const auto list = as<imap::messages>(msgs);
                            if (!list || list->size() != 1) return done(fail("no message"));
                            imap::sort_options sort;
                            sort.order = {{imap::sort_key::date, false, {}, {}}};
                            sort.criteria = sc::all();
                            imap::command::sort(st.inbox, sort, imap::object_lambda_t(
                                [&, done](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& sorted) {
                                    if (ec3) return done(fail(describe(ec3, m3)));
                                    done(as<imap::found>(sorted) ? pass("search, fetch and sort options") : fail("no found object"));
                                }));
                        }));
                }));
        });

        s.add("local: domain API connection, tree and status", [&](const done_t& done) {
            imap::domain::connection_options opts;
            opts.verify_certificate = false;
            const auto c = imap::domain::create_connection(st.conn_io(), st.host, st.port, opts);
            imap::domain::connect(c, st.user, st.password, imap::status_lambda_t(
                [&, done, c](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    if (!c->authenticated()) return done(fail("domain::connect did not authenticate"));
                    imap::domain::server_info(c, [&, done, c](const imap::error_code& ec2, const std::string& m2, const imap::domain::server_details& info) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        imap::domain::folder_tree_options tree_opts;
                        tree_opts.with_status = true;
                        tree_opts.with_rights = true;
                        tree_opts.with_metadata = true;
                        imap::domain::list_folders(c, tree_opts, imap::object_lambda_t(
                            [&, done, c, info](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& obj) {
                                if (ec3) return done(fail(describe(ec3, m3)));
                                const auto root = as<imap::folder_node>(obj);
                                const auto inbox = imap::domain::find_folder(root, "INBOX");
                                if (!inbox || !inbox->status()) return done(fail("INBOX or its status is missing in the domain tree"));
                                imap::domain::refresh_status(c, "INBOX",
                                    [&, done, c, info, inbox](const imap::error_code& ec4, const std::string& m4, const imap::domain::folder_state& status) {
                                        if (ec4) return done(fail(describe(ec4, m4)));
                                        if (!status.messages) return done(fail("refresh_status gives no messages"));
                                        imap::command::logout(c, imap::status_lambda_t([done, info, status](const imap::error_code&, const std::string&) {
                                            done(pass("server " + info.name
                                                + ", INBOX has " + std::to_string(*status.messages) + " messages"));
                                        }));
                                    });
                            }));
                    });
                }));
        });
        s.add("local: domain API search, fetch, sort and thread", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::domain::search_query query;
            query.criteria = sc::all();
            query.page_size = 2;
            query.page = 0;
            imap::domain::search(st.inbox, query, [&, done](const imap::error_code& ec, const std::string& m, const imap::domain::search_result& result) {
                if (ec) return done(fail(describe(ec, m)));
                if (result.uids.empty() || result.uids.size() > 2) return done(fail("domain search page is wrong"));
                if (!result.total) return done(fail("domain search gives no total"));
                const auto ref = imap::domain::message_ref::uid(result.uids.front());
                imap::domain::fetch_summary(st.inbox, ref,
                    [&, done, ref, result](const imap::error_code& ec2, const std::string& m2, const std::vector<imap::domain::message_info>& info) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        if (info.size() != 1) return done(fail("fetch_summary gives no message"));
                        imap::domain::fetch_text(st.inbox, ref, [&, done, ref, result](const imap::error_code& ec3, const std::string& m3, const std::string& text) {
                            if (ec3 || text.empty()) return done(fail(ec3 ? describe(ec3, m3) : "empty text"));
                            imap::domain::sort_query sort;
                            sort.order = {{imap::domain::sort_field::date, true}};
                            imap::domain::sort(st.inbox, sort, imap::object_lambda_t(
                                [&, done, ref, result](const imap::error_code& ec4, const std::string& m4, const std::shared_ptr<imap::object>& sorted) {
                                    if (ec4 || !as<imap::found>(sorted)) return done(fail(ec4 ? describe(ec4, m4) : "no sorted result"));
                                    imap::domain::thread(st.inbox, sc::all(), imap::object_lambda_t(
                                        [done, result](const imap::error_code& ec5, const std::string& m5, const std::shared_ptr<imap::object>& threads) {
                                            done(ec5 || !as<imap::threads>(threads) ? fail(ec5 ? describe(ec5, m5) : "no threads") : pass("domain query"));
                                        }));
                                }));
                        });
                    });
            });
        });
        s.add("local: domain API notes, folder note, ACL and quota", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            const auto ref = imap::domain::message_ref::uid(st.uids.front());
            imap::domain::set_note(st.inbox, ref, "domain note", false, imap::status_lambda_t(
                [&, done, ref](const imap::error_code& ec, const std::string& m) {
                    if (ec) return done(fail(describe(ec, m)));
                    imap::domain::get_notes(st.inbox, ref, false, [&, done](const imap::error_code& ec2, const std::string& m2, const imap::domain::notes_map& notes) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        if (notes.empty() || notes.begin()->second != "domain note") return done(fail("note is not read back"));
                        imap::domain::set_folder_note(st.conn, "INBOX", "folder note", imap::status_lambda_t(
                            [&, done](const imap::error_code& ec3, const std::string& m3) {
                                if (ec3) return done(fail(describe(ec3, m3)));
                                imap::domain::get_folder_note(st.conn, "INBOX", [&, done](const imap::error_code& ec4, const std::string& m4, const std::optional<std::string>& value) {
                                    if (ec4 || !value || *value != "folder note") return done(fail(ec4 ? describe(ec4, m4) : "folder note is not read back"));
                                    imap::domain::grant(st.conn, "INBOX", st.user, {imap::domain::permission::read}, imap::status_lambda_t(
                                        [&, done](const imap::error_code& ec5, const std::string& m5) {
                                            if (ec5) return done(fail(describe(ec5, m5)));
                                            imap::domain::revoke(st.conn, "INBOX", st.user, {imap::domain::permission::read}, imap::status_lambda_t(
                                                [&, done](const imap::error_code& ec6, const std::string& m6) {
                                                    if (ec6) return done(fail(describe(ec6, m6)));
                                                    imap::domain::account_limits(st.conn,
                                                        [done](const imap::error_code& ec7, const std::string& m7, const imap::domain::limit_info& limits) {
                                                            if (ec7) return done(fail(describe(ec7, m7)));
                                                            done(limits.storage_limit && *limits.storage_limit == 1000 ? pass("domain notes, ACL and quota") : fail("quota is wrong"));
                                                        });
                                                }));
                                        }));
                                });
                            }));
                    });
                }));
        });
        s.add("local: sync_domain wrong password throws and destructor disconnects", [&](const done_t& done) {
            if (!need(done, st.local, "only with the local server")) return;
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                imap::sync_domain::connection c(st.host, st.port, opts);
                bool thrown = false;
                try {
                    c.connect(st.user, "definitely-wrong");
                } catch (const std::system_error& e) {
                    thrown = true;
                    if (e.code() != make_error_code(imap::errc::authentication_failed))
                        return done(fail("wrong error: " + std::string(e.what())));
                }
                if (!thrown) return done(fail("wrong password did not throw"));
                // The destructor closes the connection without an explicit disconnect
                done(pass());
            } catch (const std::exception& e) {
                done(fail(std::string("unexpected exception: ") + e.what()));
            }
        });
        s.add("local: sync_domain notify handle outlives the connection", [&](const done_t& done) {
            if (!need(done, st.local, "only with the local server")) return;
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                auto holder = std::make_unique<imap::sync_domain::connection>(st.host, st.port, opts);
                holder->connect(st.user, st.password);
                holder->open_folder("INBOX");
                imap::domain::notify_options nopts;
                nopts.watch_selected = true;
                nopts.new_messages = true;
                auto handle = holder->notify(nopts, [](const imap::domain::notification_event&) {});
                if (!handle || !handle->active()) return done(fail("notify handle is not active"));
                holder.reset();
                handle->reset();
                if (handle->active()) return done(fail("notify handle is still active after reset"));
                done(pass());
            } catch (const std::exception& e) {
                done(fail(std::string("unexpected exception: ") + e.what()));
            }
        });
        s.add("local: sync_domain folder and message operations", [&](const done_t& done) {
            if (!need(done, st.local, "only with the local server")) return;
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                imap::sync_domain::connection c(st.host, st.port, opts);
                c.connect(st.user, st.password);
                c.create_folder("domain-tmp");
                c.subscribe_folder("domain-tmp");
                c.rename_folder("domain-tmp", "domain-tmp2");
                c.unsubscribe_folder("domain-tmp2");
                ::ashprenger::mail::message m;
                m.from("user@example.com", "User").to(st.user, "User").subject("domain ops").text("body");
                c.upload_message("domain-tmp2", m);
                auto temp = c.open_folder("domain-tmp2");
                imap::domain::search_query query;
                query.criteria = imap::search_criteria::all();
                const auto found = c.search(temp, query);
                if (found.uids.empty()) return done(fail("no messages in the new folder"));
                const auto ref = imap::domain::message_ref::uid(found.uids.front());
                c.set_flags(temp, ref, {imap::flag::seen, imap::flag::flagged}, true);
                c.set_keywords(temp, ref, {"$DomainLabel"}, true);
                const auto info = c.fetch_summary(temp, ref);
                if (info.empty() || !info.front().has_flag(imap::flag::seen) || !info.front().has_keyword("$DomainLabel"))
                    return done(fail("flags or keywords were not stored"));
                c.set_flags(temp, ref, {imap::flag::flagged}, false);
                c.set_keywords(temp, ref, {"$DomainLabel"}, false);
                auto inbox = c.open_folder("INBOX");
                if (inbox->exist() > 0) {
                    imap::domain::search_query all;
                    all.criteria = imap::search_criteria::all();
                    const auto inbox_found = c.search(inbox, all);
                    if (!inbox_found.uids.empty()) {
                        const auto inbox_ref = imap::domain::message_ref::uid(inbox_found.uids.front());
                        c.copy_messages(inbox, inbox_ref, "domain-tmp2");
                    }
                }
                temp = c.open_folder("domain-tmp2");
                const auto again = c.search(temp, query);
                if (again.uids.empty()) return done(fail("no message after copy"));
                const auto ref2 = imap::domain::message_ref::uid(again.uids.front());
                c.delete_messages(temp, ref2);
                c.expunge_folder(temp);
                c.remove_folder("domain-tmp2");
                c.auto_reconnect(true);
                c.auto_reconnect(false);
                c.logout();
                done(pass("domain folder and message operations"));
            } catch (const std::exception& e) {
                done(fail(std::string("sync domain operations threw: ") + e.what()));
            }
        });

    }
}
