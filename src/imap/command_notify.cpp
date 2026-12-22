// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// NOTIFY (RFC 5465): server-side push notification subscriptions (raw/advanced API).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    namespace {
        std::string filter_name(const notify_filter filter) {
            switch (filter) {
                case notify_filter::selected: return "selected";
                case notify_filter::selected_delayed: return "selected-delayed";
                case notify_filter::inboxes: return "inboxes";
                case notify_filter::personal: return "personal";
                case notify_filter::subscribed: return "subscribed";
                case notify_filter::subtree: return "subtree";
                case notify_filter::mailboxes: return "mailboxes";
            }
            return {};
        }

        std::string event_name(const notify_event event) {
            switch (event) {
                case notify_event::message_new: return "MessageNew";
                case notify_event::message_expunge: return "MessageExpunge";
                case notify_event::flag_change: return "FlagChange";
                case notify_event::annotation_change: return "AnnotationChange";
                case notify_event::mailbox_name: return "MailboxName";
                case notify_event::subscription_change: return "SubscriptionChange";
                case notify_event::mailbox_metadata_change: return "MailboxMetadataChange";
                case notify_event::server_metadata_change: return "ServerMetadataChange";
            }
            return {};
        }

        bool is_selected_filter(const notify_filter filter) {
            return filter == notify_filter::selected || filter == notify_filter::selected_delayed;
        }

        bool is_message_event(const notify_event event) {
            return event == notify_event::message_new || event == notify_event::message_expunge
                || event == notify_event::flag_change || event == notify_event::annotation_change;
        }

        std::optional<std::string> build_notify(const std::shared_ptr<session>& session, const notify_options& options,
            const callback_t& callback) {
            if (options.groups.empty()) {
                request::fail_with(callback, errc::invalid_argument, "NOTIFY SET needs at least one event group.");
                return std::nullopt;
            }
            bool selected_seen = false;
            std::vector<std::string> groups;
            for (const auto& group : options.groups) {
                if (is_selected_filter(group.filter)) {
                    if (selected_seen) {
                        request::fail_with(callback, errc::invalid_argument, "NOTIFY cannot have both selected and selected-delayed.");
                        return std::nullopt;
                    }
                    selected_seen = true;
                }
                std::string text = filter_name(group.filter);
                if (group.filter == notify_filter::subtree || group.filter == notify_filter::mailboxes) {
                    if (group.mailboxes.empty()) {
                        request::fail_with(callback, errc::invalid_argument, "The NOTIFY mailbox filter is empty.");
                        return std::nullopt;
                    }
                    std::vector<std::string> quoted;
                    for (const auto& mailbox : group.mailboxes) {
                        const auto value = request::quote_folder(session, mailbox, callback);
                        if (!value) return std::nullopt;
                        quoted.push_back(*value);
                    }
                    text += quoted.size() == 1 ? " " + quoted.front() : " (" + lexis::concat(quoted) + ")";
                }
                text += ' ';
                if (group.none) {
                    text += "NONE";
                } else {
                    if (group.events.empty()) {
                        request::fail_with(callback, errc::invalid_argument, "The NOTIFY event group is empty.");
                        return std::nullopt;
                    }
                    bool has_new = false, has_expunge = false, has_flag = false;
                    for (const auto& spec : group.events) {
                        if (spec.event == notify_event::message_new) has_new = true;
                        if (spec.event == notify_event::message_expunge) has_expunge = true;
                        if (spec.event == notify_event::flag_change) has_flag = true;
                        if (is_selected_filter(group.filter) && !is_message_event(spec.event)) {
                            request::fail_with(callback, errc::invalid_argument, "The selected filter accepts only message events.");
                            return std::nullopt;
                        }
                        if (!is_selected_filter(group.filter) && !spec.fetch_items.empty()) {
                            request::fail_with(callback, errc::invalid_argument, "MessageNew fetch attributes need the selected filter.");
                            return std::nullopt;
                        }
                    }
                    if (has_new != has_expunge || (has_flag && !has_new)) {
                        request::fail_with(callback, errc::invalid_argument,
                            "NOTIFY needs MessageNew and MessageExpunge together (FlagChange needs both).");
                        return std::nullopt;
                    }
                    std::vector<std::string> events;
                    for (const auto& spec : group.events) {
                        std::string one = event_name(spec.event);
                        if (one.empty()) {
                            request::fail_with(callback, errc::invalid_argument, "An unknown NOTIFY event.");
                            return std::nullopt;
                        }
                        if (spec.event == notify_event::message_new && !spec.fetch_items.empty()) {
                            std::vector<std::string> attrs;
                            if (std::ranges::find(spec.fetch_items, fetch_item::flags) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::envelope) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::size) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::internal_date) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::structure) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::body) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::preview) == spec.fetch_items.end()
                                && std::ranges::find(spec.fetch_items, fetch_item::snippet) == spec.fetch_items.end())
                                attrs.emplace_back("FLAGS");
                            else
                                for (const auto item : spec.fetch_items) {
                                    const auto name = fetch_item_name(item);
                                    if (name.empty()) {
                                        request::fail_with(callback, errc::invalid_argument, "An unsupported NOTIFY fetch item.");
                                        return std::nullopt;
                                    }
                                    attrs.emplace_back(name);
                                }
                            one += " (" + lexis::concat(attrs) + ")";
                        }
                        events.push_back(std::move(one));
                    }
                    text += "(" + lexis::concat(events) + ")";
                }
                groups.push_back("(" + text + ")");
            }
            return std::string("SET ") + (options.status_indicator ? "STATUS " : "") + lexis::concat(groups);
        }
    }

    void command::notify(const std::shared_ptr<connection> &conn, const notify_options &options, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "NOTIFY")) return;
        const auto session = detail::access::session_of(conn);
        const auto args = build_notify(session, options, callback);
        if (!args) return;
        request::process_command<request_authenticated>(session, *args, callback, std::string("NOTIFY"), std::nullopt);
    }

    void command::notify_none(const std::shared_ptr<connection> &conn, const callback_t &callback) {
        if (!require_capability(callback, capabilities_of(conn), "NOTIFY")) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn), "NONE", callback,
            std::string("NOTIFY"), std::nullopt);
    }
}
