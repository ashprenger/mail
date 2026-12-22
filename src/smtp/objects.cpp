// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The objects that the commands return
//

#include <cctype>

#include <ashprenger/mail/smtp/object_send_result.h>
#include <ashprenger/mail/smtp/object_server_info.h>

#include "access.h"
#include "reply.h"

namespace ashprenger::mail::smtp {
    json::object server_info::as_json() const {
        json::object extensions;
        for (const auto& [name, text] : map_)
            extensions.insert_or_assign(name, json::value(text));
        json::object content;
        content.insert_or_assign("domain", json::value(domain_));
        content.insert_or_assign("greeting", json::value(greeting_));
        content.insert_or_assign("extensions", json::value(extensions));
        json::object result;
        result.insert_or_assign("SERVER_INFO", json::value(content));
        return result;
    }

    const std::string& server_info::domain() const { return domain_; }
    const std::string& server_info::greeting() const { return greeting_; }

    bool server_info::has(const std::string& name) const {
        std::string upper = name;
        for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return map_.contains(upper);
    }

    std::optional<std::string> server_info::value(const std::string& name) const {
        std::string upper = name;
        for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (const auto it = map_.find(upper); it != map_.end()) return it->second;
        return std::nullopt;
    }

    bool server_info::starttls() const { return has("STARTTLS"); }

    std::optional<uint64_t> server_info::size_limit() const {
        const auto text = value("SIZE");
        if (!text || text->empty()) return std::nullopt;
        uint64_t number = 0;
        for (const char c : *text) {
            if (c < '0' || c > '9') break;
            number = number * 10 + static_cast<uint64_t>(c - '0');
        }
        return number == 0 ? std::nullopt : std::optional<uint64_t>(number);
    }

    std::vector<auth_method> server_info::auth_methods() const {
        std::vector<auth_method> result;
        const auto text = value("AUTH");
        if (!text) return result;
        std::string upper = *text;
        for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto has_word = [&upper](const std::string& word) {
            for (size_t pos = upper.find(word); pos != std::string::npos; pos = upper.find(word, pos + 1)) {
                const bool begin = pos == 0 || upper[pos - 1] == ' ';
                const bool end = pos + word.size() == upper.size() || upper[pos + word.size()] == ' ';
                if (begin && end) return true;
            }
            return false;
        };
        if (has_word("PLAIN")) result.push_back(auth_method::plain);
        if (has_word("LOGIN")) result.push_back(auth_method::login);
        if (has_word("XOAUTH2")) result.push_back(auth_method::oauth);
        if (has_word("OAUTHBEARER")) result.push_back(auth_method::oauthbearer);
        if (has_word("SCRAM-SHA-256")) result.push_back(auth_method::scram_sha256);
        if (has_word("CRAM-MD5")) result.push_back(auth_method::cram_md5);
        return result;
    }

    bool server_info::supports(const auth_method method) const {
        for (const auto m : auth_methods())
            if (m == method) return true;
        return false;
    }

    std::shared_ptr<server_info> detail::access::make_server_info(const reply& answer) {
        const auto self = std::shared_ptr<server_info>(new server_info());
        auto& o = *self;
        for (size_t i = 0; i < answer.lines.size(); ++i) {
            const auto& line = answer.lines[i];
            const auto space = line.find(' ');
            if (i == 0) {
                o.domain_ = line.substr(0, space);
                if (space != std::string::npos) o.greeting_ = line.substr(space + 1);
                continue;
            }
            std::string name = line.substr(0, space);
            for (auto& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (name.empty()) continue;
            o.map_[name] = space == std::string::npos ? std::string() : line.substr(space + 1);
        }
        return self;
    }

    json::object send_result::as_json() const {
        json::value accepted = json::value::empty_array();
        for (const auto& email : accepted_) accepted.push_back(json::value(email));
        json::value rejected = json::value::empty_array();
        for (const auto& item : rejected_) {
            json::object one;
            one.insert_or_assign("email", json::value(item.email));
            one.insert_or_assign("code", json::value(static_cast<std::int64_t>(item.code)));
            one.insert_or_assign("status", json::value(item.status));
            one.insert_or_assign("reason", json::value(item.reason));
            rejected.push_back(json::value(one));
        }
        json::object content;
        content.insert_or_assign("message_id", json::value(message_id_));
        content.insert_or_assign("size", json::value(static_cast<std::uint64_t>(size_)));
        content.insert_or_assign("accepted", accepted);
        content.insert_or_assign("rejected", rejected);
        content.insert_or_assign("server", json::value(server_text_));
        json::object result;
        result.insert_or_assign("SEND_RESULT", json::value(content));
        return result;
    }

    const std::vector<std::string>& send_result::accepted() const { return accepted_; }
    const std::vector<rejected_recipient>& send_result::rejected() const { return rejected_; }
    bool send_result::all_accepted() const { return rejected_.empty(); }
    const std::string& send_result::message_id() const { return message_id_; }
    uint64_t send_result::size() const { return size_; }
    const std::string& send_result::server_text() const { return server_text_; }
}
