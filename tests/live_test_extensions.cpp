// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

#include "live_test_support.h"

namespace live_imap_test {
    void add_extension_tests(suite& s, state& st) {
        s.add("language: select and list the available languages", [&](const done_t& done) {
            if (!need(done, st.supports("LANGUAGE"), "no LANGUAGE")) return;
            imap::command::language(st.conn, std::vector<std::string>{"de", "en"}, imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& msg, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, msg)));
                    const auto result = as<imap::languages>(obj);
                    if (!result) return done(fail("no languages object"));
                    if (!result->active()) return done(fail("no active language"));
                    if (std::find(result->tags().begin(), result->tags().end(), *result->active()) == result->tags().end())
                        return done(fail("the active language is not in the list"));
                    const auto active = *result->active();
                    imap::command::language(st.conn, imap::status_lambda_t([done, active](const imap::error_code& ec2, const std::string& m2) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        done(pass("active " + active));
                    }));
                }));
        });
        s.add("annotate: append, fetch, store and search an annotation", [&](const done_t& done) {
            if (!need(done, st.logged_in && st.supports("ANNOTATE-EXPERIMENT-1"), "no ANNOTATE")) return;
            const std::string folder_name = st.work_name + "_ann";
            std::vector<imap::append_item> items(1);
            items[0].mail.from(st.user, "Tester").to(st.user, "Tester").subject("Annotated").text("The annotation message.");
            imap::annotation_entry first;
            first.name = "/comment";
            first.attributes.push_back({"value.priv", "the first note"});
            items[0].annotations.push_back(first);
            imap::command::create(st.conn, folder_name, imap::status_lambda_t(
                [&, done, folder_name, items](const imap::error_code& ec0, const std::string& m0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    imap::command::append(st.conn, folder_name, items, imap::object_lambda_t(
                        [&, done, folder_name](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>&) {
                            if (ec) return done(fail(describe(ec, m)));
                            imap::command::select(st.conn, folder_name, imap::object_lambda_t(
                                [&, done, folder_name](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                    if (ec2) return done(fail(describe(ec2, m2)));
                                    const auto folder = as<imap::objects::folder>(obj);
                                    if (!folder) return done(fail("no folder object"));
                                    imap::annotation_request query;
                                    query.entries = {"/comment"};
                                    query.attributes = {"value.priv"};
                                    imap::command::fetch(folder, imap::message_set::all_uids(), {}, {}, query, imap::object_lambda_t(
                                        [&, done, folder_name, query, folder](const imap::error_code& ec3, const std::string& m3, const std::shared_ptr<imap::object>& msgs) {
                                            std::string problem;
                                            if (ec3) problem = describe(ec3, m3);
                                            else {
                                                const auto list = as<imap::messages>(msgs);
                                                if (!list || list->size() != 1) problem = "one message is expected";
                                                else {
                                                    const auto& annotations = (**list->begin()).annotations();
                                                    if (annotations.size() != 1 || annotations[0].name != "/comment"
                                                        || annotations[0].attributes.empty() || annotations[0].attributes[0].value != "the first note")
                                                        problem = "the annotation of APPEND is wrong";
                                                }
                                            }
                                            if (!problem.empty()) return done(fail(problem));
                                            imap::annotation_entry update;
                                            update.name = "/comment";
                                            update.attributes.push_back({"value.priv", "the second note"});
                                            imap::command::store_annotations(folder, imap::message_set::all_uids(), {update}, imap::status_lambda_t(
                                                [&, done, folder_name, query, folder](const imap::error_code& ec4, const std::string& m4) {
                                                    if (ec4) return done(fail(describe(ec4, m4)));
                                                    imap::command::fetch(folder, imap::message_set::all_uids(), {}, {}, query, imap::object_lambda_t(
                                                        [&, done, folder_name, folder](const imap::error_code& ec5, const std::string& m5, const std::shared_ptr<imap::object>& msgs2) {
                                                            std::string problem2;
                                                            if (ec5) problem2 = describe(ec5, m5);
                                                            else {
                                                                const auto list = as<imap::messages>(msgs2);
                                                                if (!list || list->size() != 1 || (**list->begin()).annotations().empty()
                                                                    || (**list->begin()).annotations()[0].attributes.empty()
                                                                    || (**list->begin()).annotations()[0].attributes[0].value != "the second note")
                                                                    problem2 = "the stored annotation is wrong";
                                                            }
                                                            if (!problem2.empty()) return done(fail(problem2));
                                                            imap::command::search(folder, sc::annotation("/comment", "value.priv", "the second note"),
                                                                imap::object_lambda_t([&, done, folder_name](const imap::error_code& ec6, const std::string& m6, const std::shared_ptr<imap::object>& found) {
                                                                    const bool ok = !ec6 && found_size(found) == 1;
                                                                    imap::command::examine(st.conn, "INBOX", imap::object_lambda_t(
                                                                        [&, done, folder_name, ok, ec6, m6](const imap::error_code&, const std::string&, const std::shared_ptr<imap::object>&) {
                                                                            imap::command::remove(st.conn, folder_name, imap::status_lambda_t(
                                                                                [done, ok, ec6, m6](const imap::error_code& ec7, const std::string& m7) {
                                                                                    if (ec7) return done(fail(describe(ec7, m7)));
                                                                                    if (!ok) return done(fail(ec6 ? describe(ec6, m6) : "the annotation search is wrong"));
                                                                                    done(pass("fetch, store and search of ANNOTATION"));
                                                                                }));
                                                                        }));
                                                                }));
                                                        }));
                                                }));
                                        }));
                                }));
                        }));
                }));
        });
        s.add("convert: conversions and converted parts", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("CONVERT") && st.supports("BINARY"), "no CONVERT or BINARY")) return;
            imap::command::conversions(st.conn, "text/plain", "text/plain", imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto list = as<imap::conversions>(obj);
                    if (!list || list->empty() || (*list->begin()).parameters.empty()) return done(fail("no CONVERSION response"));
                    imap::conversion_parameters params;
                    params.target_type = "text/plain";
                    params.parameters = {{"charset", "utf-8"}};
                    const std::vector<imap::convert_item> items = {
                        {imap::convert_item_kind::binary, "1", std::nullopt, std::nullopt},
                        {imap::convert_item_kind::binary_size, "1", std::nullopt, std::nullopt},
                        {imap::convert_item_kind::available_conversions, "1", std::nullopt, std::nullopt}};
                    imap::command::convert(st.inbox, imap::message_set::uid(st.uids.front()), params, items,
                        result_of(done, [](const auto& result_obj) {
                            const auto result = as<imap::converted>(result_obj);
                            if (!result || result->messages().size() != 1) return fail("no converted message");
                            const auto& values = result->messages().front().values;
                            if (values.size() != 3) return fail("three converted values are expected");
                            if (!values[0].data || values[0].data->find("The first message.") == std::string::npos)
                                return fail("BINARY data is wrong: " + values[0].data.value_or(""));
                            if (!values[1].size || *values[1].size != values[0].data->size()) return fail("BINARY.SIZE is wrong");
                            if (values[2].types.empty()) return fail("AVAILABLECONVERSIONS is empty");
                            return pass("BINARY, BINARY.SIZE and AVAILABLECONVERSIONS");
                        }), imap::numbering::uid);
                }));
        });

        // ------------------------------------------------------------ the end
        s.add("condstore: select, highest modseq and CHANGEDSINCE", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("CONDSTORE"), "no CONDSTORE")) return;
            imap::select_parameters params;
            params.condstore = true;
            imap::command::select(st.conn, "INBOX", params, imap::object_lambda_t(
                [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                    if (ec) return done(fail(describe(ec, m)));
                    const auto folder = as<imap::objects::folder>(obj);
                    if (!folder || folder->highest_mod_seq() == 0) return done(fail("no HIGHESTMODSEQ"));
                    imap::fetch_modifiers modifiers;
                    modifiers.changed_since = 0;
                    std::vector<imap::fetch_item> items = {imap::fetch_item::modseq};
                    imap::command::fetch(folder, imap::message_set::uid(st.uids.front()), items, {}, {}, modifiers,
                        imap::object_lambda_t([&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& msgs) {
                            if (ec2) return done(fail(describe(ec2, m2)));
                            const auto list = as<imap::messages>(msgs);
                            if (!list || list->empty()) return done(fail("no message"));
                            const auto& msg = **list->begin();
                            done(msg.modseq() && *msg.modseq() > 0 ? pass("modseq " + std::to_string(*msg.modseq()))
                                : fail("no MODSEQ"));
                        }));
                }));
        });
        s.add("qresync: select with QRESYNC", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("QRESYNC") && st.supports("ENABLE")
                && st.supports("UNSELECT"), "no QRESYNC")) return;
            imap::command::select(st.conn, "INBOX", imap::object_lambda_t(
                [&, done](const imap::error_code& ec0, const std::string& m0, const std::shared_ptr<imap::object>& obj0) {
                    if (ec0) return done(fail(describe(ec0, m0)));
                    const auto selected = as<imap::objects::folder>(obj0);
                    if (!selected) return done(fail("no folder object"));
                    st.inbox = selected;
                    imap::command::unselect(selected, imap::status_lambda_t(
                        [&, done, selected](const imap::error_code& ec1, const std::string& m1) {
                            if (ec1) return done(fail(describe(ec1, m1)));
                            imap::command::enable(st.conn, "QRESYNC", imap::status_lambda_t(
                                [&, done, selected](const imap::error_code& ec, const std::string& m) {
                                    if (ec) return done(fail(describe(ec, m)));
                                    imap::select_parameters params;
                                    params.qresync.emplace();
                                    params.qresync->uid_validity = selected->uid_validity();
                                    params.qresync->mod_seq = 0;
                                    params.qresync->known_uids = imap::message_set::uids(st.uids);
                                    imap::command::select(st.conn, "INBOX", params, imap::object_lambda_t(
                                        [&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                                            if (ec2) return done(fail(describe(ec2, m2)));
                                            const auto folder = as<imap::objects::folder>(obj);
                                            if (!folder || folder->highest_mod_seq() == 0) return done(fail("no HIGHESTMODSEQ"));
                                            st.inbox = folder;
                                            done(pass("highest modseq " + std::to_string(folder->highest_mod_seq())));
                                        }));
                                }));
                        }));
                }));
        });
        s.add("fetch: SAVEDATE and PREVIEW", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty()
                && (st.supports("SAVEDATE") || st.supports("PREVIEW")), "no SAVEDATE or PREVIEW")) return;
            std::vector<imap::fetch_item> items;
            if (st.supports("SAVEDATE")) items.push_back(imap::fetch_item::savedate);
            if (st.supports("PREVIEW")) items.push_back(imap::fetch_item::preview);
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.front()), items, result_of(done, [&](const auto& obj) {
                const auto list = as<imap::messages>(obj);
                if (!list || list->empty()) return fail("no message");
                const auto& msg = **list->begin();
                if (st.supports("SAVEDATE") && !msg.savedate()) return fail("no SAVEDATE");
                if (st.supports("PREVIEW") && !msg.preview()) return fail("no PREVIEW");
                std::string description;
                if (msg.savedate()) description += "savedate ";
                if (msg.preview()) description += "preview";
                return pass(description);
            }));
        });
        s.add("esort: SORT with RETURN options", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("SORT") && st.supports("ESORT"), "no ESORT")) return;
            const std::vector<imap::sort_by> order = {{imap::sort_key::date, false, {}, {}}};
            imap::command::sort(st.inbox, order, sc::all(), {imap::search::ret::min, imap::search::ret::max,
                imap::search::ret::count, imap::search::ret::all}, result_of(done, [&](const auto& obj) {
                const auto found = as<imap::found>(obj);
                if (!found) return fail("no found object");
                if (!found->count() || *found->count() != found->size()) return fail("COUNT differs from the set");
                return pass("count " + std::to_string(*found->count()));
            }));
        });
        s.add("sort by display name", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("SORT") && st.supports("SORT=DISPLAY"), "no SORT=DISPLAY")) return;
            const std::vector<imap::sort_by> order = {{imap::sort_key::display, false, {}, {}}};
            imap::command::sort(st.inbox, order, sc::all(), result_of(done, [&](const auto& obj) {
                return as<imap::found>(obj) ? pass() : fail("no found object");
            }));
        });
        s.add("search: WITHIN OLDER and YOUNGER", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("WITHIN"), "no WITHIN")) return;
            imap::command::search(st.inbox, sc::older(std::chrono::hours(24)) || sc::younger(std::chrono::hours(24)),
                result_of(done, [&](const auto& obj) {
                    return as<imap::found>(obj) ? pass() : fail("no found object");
                }));
        });
        s.add("search: SAVEDATE keys", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && st.supports("SAVEDATE"), "no SAVEDATE")) return;
            const std::chrono::year_month_day future {std::chrono::year(2100), std::chrono::January, std::chrono::day(1)};
            imap::command::search(st.inbox, sc::saved_before(future), result_of(done, [&](const auto& obj) {
                const auto found = as<imap::found>(obj);
                return found && found->size() == st.inbox->exist() ? pass(std::to_string(found->size()) + " saved before 2100")
                    : fail("wrong SAVEDBEFORE result");
            }));
        });
        s.add("objectid: EMAILID, THREADID and MAILBOXID", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty() && st.supports("OBJECTID"), "no OBJECTID")) return;
            imap::command::fetch(st.inbox, imap::message_set::uid(st.uids.front()),
                {imap::fetch_item::emailid, imap::fetch_item::threadid}, imap::object_lambda_t(
                    [&, done](const imap::error_code& ec, const std::string& m, const std::shared_ptr<imap::object>& obj) {
                        if (ec) return done(fail(describe(ec, m)));
                        const auto list = as<imap::messages>(obj);
                        if (!list || list->empty()) return done(fail("no message"));
                        const auto& msg = **list->begin();
                        if (!msg.emailid() || !msg.threadid()) return done(fail("no EMAILID or THREADID"));
                        imap::command::status(st.conn, "INBOX", {imap::status_item::mailbox_id}, imap::object_lambda_t(
                            [&, done](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& stobj) {
                                if (ec2) return done(fail(describe(ec2, m2)));
                                const auto status = as<imap::folder_status>(stobj);
                                if (!status || !status->mailbox_id() || status->mailbox_id()->empty()) return done(fail("no MAILBOXID"));
                                const auto value = status->value(imap::status_item::mailbox_id);
                                if (!value || !value->is_text() || value->text() != status->mailbox_id())
                                    return done(fail("value(mailbox_id) does not return the id"));
                                done(pass("EMAILID " + *msg.emailid() + ", mailbox id " + *value->text()));
                            }));
                    }));
        });

        s.add("domain: server info, folder tree and folder status", [&](const done_t& done) {
            if (!need(done, st.logged_in, "no login")) return;
            imap::domain::server_info(st.conn, [&, done](const imap::error_code& ec, const std::string& m, const imap::domain::server_details& info) {
                if (ec || info.name.empty()) return done(fail(ec ? describe(ec, m) : "no server name"));
                imap::domain::list_folders(st.conn, imap::object_lambda_t(
                    [&, done, info](const imap::error_code& ec2, const std::string& m2, const std::shared_ptr<imap::object>& obj) {
                        if (ec2) return done(fail(describe(ec2, m2)));
                        const auto root = as<imap::folder_node>(obj);
                        if (!imap::domain::find_folder(root, "INBOX")) return done(fail("INBOX is not in the domain tree"));
                        imap::domain::refresh_status(st.conn, "INBOX", [&, done, info](const imap::error_code& ec3, const std::string& m3, const imap::domain::folder_state& state) {
                            if (ec3) return done(fail(describe(ec3, m3)));
                            if (!state.messages) return done(fail("refresh_status gives no messages"));
                            done(pass(info.name + ", INBOX " + std::to_string(*state.messages)));
                        });
                    }));
            });
        });
        s.add("domain: search, fetch, sort and thread", [&](const done_t& done) {
            if (!need(done, st.inbox != nullptr && !st.uids.empty(), "INBOX is empty")) return;
            imap::domain::search_query query;
            query.criteria = sc::all();
            query.page_size = 2;
            imap::domain::search(st.inbox, query, [&, done](const imap::error_code& ec, const std::string& m, const imap::domain::search_result& result) {
                if (ec || result.uids.empty()) return done(fail(ec ? describe(ec, m) : "domain search is empty"));
                const auto ref = imap::domain::message_ref::uid(result.uids.front());
                imap::domain::fetch_summary(st.inbox, ref, [&, done, ref](const imap::error_code& ec2, const std::string& m2, const std::vector<imap::domain::message_info>& messages) {
                    if (ec2 || messages.size() != 1) return done(fail(ec2 ? describe(ec2, m2) : "fetch_summary gives no message"));
                    imap::domain::fetch_text(st.inbox, ref, [&, done](const imap::error_code& ec3, const std::string& m3, const std::string& text) {
                        if (ec3 || text.empty()) return done(fail(ec3 ? describe(ec3, m3) : "fetch_text is empty"));
                        imap::domain::sort_query sort;
                        sort.order = {{imap::domain::sort_field::date, false}};
                        imap::domain::sort(st.inbox, sort, imap::object_lambda_t(
                            [&, done](const imap::error_code& ec4, const std::string& m4, const std::shared_ptr<imap::object>& sorted) {
                                if (ec4 || !as<imap::found>(sorted)) return done(fail(ec4 ? describe(ec4, m4) : "no sorted result"));
                                imap::domain::thread(st.inbox, sc::all(), imap::object_lambda_t(
                                    [done](const imap::error_code& ec5, const std::string& m5, const std::shared_ptr<imap::object>& threads) {
                                        done(ec5 || !as<imap::threads>(threads) ? fail(ec5 ? describe(ec5, m5) : "no threads") : pass("domain search/fetch/sort/thread"));
                                    }));
                            }));
                    });
                });
            });
        });
        s.add("sync_domain: connection (folders, status, open, search, fetch, server id)", [&](const done_t& done) {
            try {
                imap::sync_domain::connection_options opts;
                opts.protection = imap::security::tls;
                opts.verify_certificate = false;
                imap::sync_domain::connection c(st.host, st.port, opts);
                c.connect(st.user, st.password);
                imap::sync_domain::server_id id;
                id.name = "ashprenger-mail-sync-test";
                const auto info = c.server_info(id);
                if (info.name.empty()) return done(fail("no server name"));
                const auto root = c.list_folders();
                if (!imap::domain::find_folder(root, "INBOX")) return done(fail("INBOX is not in the sync tree"));
                const auto state = c.refresh_status("INBOX");
                if (!state.uid_validity) return done(fail("no UIDVALIDITY in the sync status"));
                const auto folder = c.open_folder("INBOX");
                if (!folder || folder->invalid() || folder->path() != "INBOX")
                    return done(fail("INBOX is not selected by sync open_folder"));
                imap::domain::search_query query;
                query.criteria = imap::search_criteria::all();
                const auto result = c.search(folder, query);
                if (result.uids.empty()) return done(fail("no messages in the sync search"));
                const auto ref = imap::domain::message_ref::uid(result.uids.front());
                const auto messages = c.fetch_summary(folder, ref);
                if (messages.empty() || !messages.front().uid) return done(fail("no summary in the sync fetch"));
                const auto text = c.fetch_text(folder, ref);
                if (text.empty()) return done(fail("empty text in the sync fetch"));
                done(pass("sync domain, " + std::to_string(result.uids.size()) + " messages"));
            } catch (const std::exception& e) {
                done(fail(std::string("sync domain threw: ") + e.what()));
            }
        });
    }
}
