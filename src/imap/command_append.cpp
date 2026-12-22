// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The commands of the IMAP client (a group of commands).
//

#include "command_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::commands;

    // ======================================================================
    // The commands of the authenticated state
    // ======================================================================
    namespace {
        std::optional<std::string> render_append_mail(const mail::message& mail, const callback_t& callback) {
            if (const auto problem = mail.problem(); !problem.empty()) {
                request::fail_with(callback, errc::invalid_argument, problem);
                return std::nullopt;
            }
            const auto rendered = ::ashprenger::mail::detail::access::render(mail, {});
            std::string problem;
            const auto text = ::ashprenger::mail::detail::whole_text(rendered, problem);
            if (!text) {
                request::fail_with(callback, errc::invalid_argument, problem.empty() ? "The message cannot be rendered." : problem);
                return std::nullopt;
            }
            return text;
        }

        std::optional<std::string> append_flags_checked(const std::vector<flag::flag_t>& flags,
            const std::vector<std::string>& keywords, const callback_t& callback) {
            bool ok = true;
            auto text = append_flags(flags, keywords, ok);
            if (!ok) {
                request::fail_with(callback, errc::invalid_argument, "The flags or the keywords of APPEND are wrong.");
                return std::nullopt;
            }
            return text;
        }

        bool build_catenate(const std::vector<catenate_part>& parts, std::string& out, std::string& problem) {
            if (parts.empty()) {
                problem = "CATENATE has no parts.";
                return false;
            }
            out = "CATENATE (";
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (i) out.push_back(' ');
                if (parts[i].type == catenate_part::kind::text) {
                    if (parts[i].value.find('\0') != std::string::npos) {
                        problem = "A text of CATENATE contains NUL.";
                        return false;
                    }
                    out += "TEXT ";
                    out += lexis::make_literal(parts[i].value);
                } else {
                    std::string url = parts[i].value;
                    if (parts[i].origin.has_value() != parts[i].count.has_value()) {
                        problem = "URL-PARTIAL needs both origin and count.";
                        return false;
                    }
                    if (parts[i].origin) {
                        if (*parts[i].count == 0 || *parts[i].count > UINT64_MAX - *parts[i].origin) {
                            problem = "The range of URL-PARTIAL is wrong.";
                            return false;
                        }
                        url += ";PARTIAL=" + std::to_string(*parts[i].origin) + "." + std::to_string(*parts[i].count);
                    }
                    const auto quoted = lexis::quote(url);
                    if (!quoted) {
                        problem = "A URL of CATENATE is wrong.";
                        return false;
                    }
                    out += "URL ";
                    out += *quoted;
                }
            }
            out += ')';
            return true;
        }

        std::optional<std::string> build_catenate_append(const std::shared_ptr<connection>& conn, const folder_ref& folder,
            const std::vector<catenate_part>& parts, const std::vector<flag::flag_t>& flags,
            const std::vector<std::string>& keywords, const std::optional<std::chrono::sys_seconds>& date,
            const callback_t& callback) {
            for (const auto& part : parts)
                if (part.origin && !require_capability(callback, capabilities_of(conn), "URL-PARTIAL")) return std::nullopt;
            if (!require_capability(callback, capabilities_of(conn), "CATENATE")) return std::nullopt;
            std::string catenate, problem;
            if (!build_catenate(parts, catenate, problem)) {
                request::fail_with(callback, errc::invalid_argument, problem);
                return std::nullopt;
            }
            const auto flags_text = append_flags_checked(flags, keywords, callback);
            if (!flags_text) return std::nullopt;
            const auto quoted = quote_folder(conn, folder, callback);
            if (!quoted) return std::nullopt;
            const std::string date_text = date ? imap_date(*date) : std::string();
            return lexis::concat({*quoted, *flags_text, date_text, catenate});
        }
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const mail::message &mail,
        const callback_t &callback) {
        append(conn, folder, mail, append_options{}, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const mail::message &mail,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords, const callback_t &callback) {
        append_options options;
        options.flags = flags;
        options.keywords = keywords;
        append(conn, folder, mail, options, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const mail::message &mail,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords,
        const std::chrono::sys_seconds date, const callback_t &callback) {
        append_options options;
        options.flags = flags;
        options.keywords = keywords;
        options.date = date;
        append(conn, folder, mail, options, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const mail::message &mail,
        const append_options &options, const callback_t &callback) {
        const auto text = render_append_mail(mail, callback);
        if (!text) return;
        const auto flags_text = append_flags_checked(options.flags, options.keywords, callback);
        if (!flags_text) return;
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;
        const std::string date_text = options.date ? imap_date(*options.date) : std::string();
        request::process_command<request_authenticated>(detail::access::session_of(conn),
            lexis::concat({*quoted, *flags_text, date_text, lexis::make_literal(*text)}), callback, std::string("APPEND"), object::t_uidplus);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<catenate_part> &parts,
        const callback_t &callback) {
        append(conn, folder, parts, append_options{}, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<catenate_part> &parts,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords, const callback_t &callback) {
        append_options options;
        options.flags = flags;
        options.keywords = keywords;
        append(conn, folder, parts, options, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<catenate_part> &parts,
        const std::vector<flag::flag_t> &flags, const std::vector<std::string> &keywords,
        const std::chrono::sys_seconds date, const callback_t &callback) {
        append_options options;
        options.flags = flags;
        options.keywords = keywords;
        options.date = date;
        append(conn, folder, parts, options, callback);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<catenate_part> &parts,
        const append_options &options, const callback_t &callback) {
        const auto args = build_catenate_append(conn, folder, parts, options.flags, options.keywords, options.date, callback);
        if (!args) return;
        request::process_command<request_authenticated>(detail::access::session_of(conn),
            *args, callback, std::string("APPEND"), object::t_uidplus);
    }

    void command::append(const std::shared_ptr<connection> &conn, const folder_ref &folder, const std::vector<append_item> &messages,
        const callback_t &callback) {
        if (messages.empty()) return request::fail(callback, "No messages for APPEND.");
        if (messages.size() > 1 && !require_capability(callback, capabilities_of(conn), "MULTIAPPEND")) return;
        const auto quoted = quote_folder(conn, folder, callback);
        if (!quoted) return;
        std::vector<std::string> args {*quoted};
        for (const auto& item : messages) {
            const auto text = render_append_mail(item.mail, callback);
            if (!text) return;
            const auto flags_text = append_flags_checked(item.flags, item.keywords, callback);
            if (!flags_text) return;
            const auto date_text = item.date ? imap_date(*item.date) : std::string();
            std::string annotation_text;
            if (!item.annotations.empty()) {
                if (!require_capability(callback, capabilities_of(conn), "ANNOTATE-EXPERIMENT-1")) return;
                std::string problem;
                if (!build_annotation_store(item.annotations, annotation_text, problem)) return request::fail(callback, problem);
            }
            args.push_back(lexis::concat({*flags_text, date_text, annotation_text, lexis::make_literal(*text)}));
        }
        request::process_command<request_authenticated>(detail::access::session_of(conn),
            lexis::concat(args), callback, std::string("APPEND"), object::t_uidplus);
    }
}
