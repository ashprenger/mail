// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP result objects: data, JSON and building from the server answers (a domain group).
//

#include "objects_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::objects_helpers;

    // ---------------------------------------------------------------- object_message

    uint64_t message::number() const { return number_; }
    std::optional<uint64_t> message::uid() const { return uid_; }
    std::optional<uint64_t> message::size() const { return size_; }
    std::optional<uint64_t> message::modseq() const { return modseq_; }
    std::optional<std::chrono::sys_seconds> message::savedate() const { return savedate_; }
    const std::optional<std::string>& message::emailid() const { return emailid_; }
    const std::optional<std::string>& message::threadid() const { return threadid_; }
    const std::optional<std::string>& message::preview() const { return preview_; }
    const std::optional<std::string>& message::snippet() const { return snippet_; }
    std::optional<std::chrono::sys_seconds> message::internal_date() const { return internal_date_; }
    bool message::has_flag(const flag::flag_t flag) const { return flags_ && flags_->contains(flag); }
    bool message::has_keyword(const std::string& keyword) const { return keywords_.contains(keyword); }
    const std::unordered_set<std::string>& message::keywords() const { return keywords_; }
    const std::optional<std::string>& message::subject() const { return subject_; }
    const std::optional<std::string>& message::date() const { return date_; }
    const std::optional<std::string>& message::message_id() const { return message_id_; }
    const std::optional<std::string>& message::in_reply_to() const { return in_reply_to_; }
    const std::vector<mail_address>& message::from() const { return from_; }
    const std::vector<mail_address>& message::to() const { return to_; }
    const std::vector<mail_address>& message::cc() const { return cc_; }
    const std::vector<mail_address>& message::bcc() const { return bcc_; }
    const std::vector<mail_address>& message::reply_to() const { return reply_to_; }
    const std::vector<attachment>& message::attachments() const { return attachments_; }
    const std::optional<std::string>& message::body() const { return body_; }
    const std::vector<fetched_section>& message::sections() const { return sections_; }
    const std::vector<annotation_entry>& message::annotations() const { return annotations_; }
    const std::shared_ptr<const mail::message>& message::content() const { return content_; }

    json::object message::as_json() const {
        const auto addresses = [](const std::vector<mail_address>& list) {
            auto array = json::value::empty_array();
            for (const auto& item : list) {
                json::object address;
                if (!item.name.empty()) address["name"] = json::value(item.name);
                address["email"] = json::value(item.email);
                array.emplace_back(std::move(address));
            }
            return array;
        };

        json::object content;
        content["number"] = json::value(number_);
        if (uid_) content["uid"] = json::value(*uid_);
        if (size_) content["size"] = json::value(*size_);
        if (internal_date_) content["internal_date"] = json::value(static_cast<std::uint64_t>(internal_date_->time_since_epoch().count()));
        if (flags_) {
            auto array = json::value::empty_array();
            for (const auto value : *flags_) array.emplace_back(std::string(flag_name(value)));
            for (const auto& keyword : keywords_) array.emplace_back(keyword);
            content["flags"] = std::move(array);
        }
        if (subject_) content["subject"] = json::value(*subject_);
        if (date_) content["date"] = json::value(*date_);
        if (message_id_) content["message_id"] = json::value(*message_id_);
        if (in_reply_to_) content["in_reply_to"] = json::value(*in_reply_to_);
        if (modseq_) content["modseq"] = json::value(*modseq_);
        if (savedate_) content["savedate"] = json::value(static_cast<std::uint64_t>(savedate_->time_since_epoch().count()));
        if (emailid_) content["emailid"] = *emailid_;
        if (threadid_) content["threadid"] = *threadid_;
        if (preview_) content["preview"] = *preview_;
        if (snippet_) content["snippet"] = *snippet_;
        if (!from_.empty()) content["from"] = addresses(from_);
        if (!to_.empty()) content["to"] = addresses(to_);
        if (!cc_.empty()) content["cc"] = addresses(cc_);
        if (!bcc_.empty()) content["bcc"] = addresses(bcc_);
        if (!reply_to_.empty()) content["reply_to"] = addresses(reply_to_);
        if (!attachments_.empty()) {
            auto array = json::value::empty_array();
            for (const auto& item : attachments_) {
                json::object file;
                file["part"] = json::value(item.part);
                if (!item.filename.empty()) file["filename"] = json::value(item.filename);
                file["type"] = json::value(item.type);
                file["size"] = json::value(item.size);
                if (!item.disposition.empty()) file["disposition"] = item.disposition;
                if (!item.content_id.empty()) file["content_id"] = item.content_id;
                array.emplace_back(std::move(file));
            }
            content["attachments"] = std::move(array);
        }
        if (body_) content["body"] = *body_;
        json::object result;
        result["MESSAGE"] = std::move(content);
        return result;
    }

    json::object messages::as_json() const {
        json::object result;
        result["MESSAGES"] = items_ | std::views::transform([](const auto& item) { return item->as_json(); });
        return result;
    }


    std::shared_ptr<message> detail::access::make_message(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<message>(new message());
        auto& o = *self;
        const auto* number = parsed.get_if<uint64_t>(lexis::arg_t::nz_number);
        const auto* data = parsed.get_if<std::shared_ptr<lexis::msg_att>>(lexis::arg_t::msg_att_list);
        if (!number || !data || !*data) throw std::invalid_argument("Invalid FETCH.");
        o.number_ = *number;
        const auto& att = **data;

        o.uid_ = att.uid;
        o.size_ = att.size;
        o.modseq_ = att.modseq;
        if (att.internal_date) o.internal_date_ = internal::parse_imap_date(*att.internal_date);
        if (att.savedate) o.savedate_ = internal::parse_imap_date(*att.savedate);
        o.emailid_ = att.emailid;
        o.threadid_ = att.threadid;
        o.preview_ = att.preview;
        o.snippet_ = att.snippet;

        if (att.flags) {
            o.flags_.emplace();
            for (const auto& name : *att.flags) {
                bool system = false;
                for (const auto value : {flag::seen, flag::answered, flag::flagged, flag::deleted, flag::draft, flag::recent})
                    if (lexis::iequals(name, flag_name(value))) {
                        o.flags_->insert(value);
                        system = true;
                        break;
                    }
                if (!system) o.keywords_.insert(name);
            }
        }

        if (att.env) {
            const auto& env = *att.env;
            if (env.subject) o.subject_ = mime::decode_header(*env.subject);
            o.date_ = env.date;
            o.message_id_ = env.message_id;
            o.in_reply_to_ = env.in_reply_to;
            o.from_ = convert_addresses(env.from);
            o.to_ = convert_addresses(env.to);
            o.cc_ = convert_addresses(env.cc);
            o.bcc_ = convert_addresses(env.bcc);
            o.reply_to_ = convert_addresses(env.reply_to);
        }

        if (att.body_structure) collect_attachments(*att.body_structure, "", o.attachments_);
        for (const auto& entry : att.annotations) {
            annotation_entry item;
            item.name = entry.entry;
            for (const auto& attribute : entry.attributes)
                item.attributes.push_back({attribute.name, attribute.value});
            o.annotations_.push_back(std::move(item));
        }

        const auto to_fetched = [](const lexis::body_section& section) {
            fetched_section item;
            item.section = section.section;
            item.binary = section.binary;
            item.size_only = section.size_only;
            item.origin = section.origin;
            item.size = section.size;
            item.data = section.data;
            return item;
        };
        bool has_full_header = false;
        std::string header_data;
        bool has_full_text = false;
        std::string text_data;
        for (const auto& section : att.sections) {
            o.sections_.push_back(to_fetched(section));
            // The whole message: BODY[] (or RFC822); a partial fetch is not the whole message
            if (section.section.empty() && !section.origin && section.data && !section.binary) {
                o.body_ = *section.data;
                if (!o.content_)
                    if (auto content = mail::message::parse(*o.body_))
                        o.content_ = std::make_shared<const mail::message>(std::move(*content));
            }
            if (!section.binary && !section.origin && section.data) {
                if (section.section == "HEADER") {
                    has_full_header = true;
                    header_data = *section.data;
                } else if (section.section == "TEXT") {
                    has_full_text = true;
                    text_data = *section.data;
                }
            }
        }
        if (!o.content_) {
            if (has_full_header) {
                std::string raw = header_data;
                if (raw.ends_with("\r\n\r\n")) {}
                else if (raw.ends_with("\r\n")) raw += "\r\n";
                else raw += "\r\n\r\n";
                if (has_full_text) raw += text_data;
                if (auto content = mail::message::parse(raw))
                    o.content_ = std::make_shared<const mail::message>(std::move(*content));
            }
        }
        return self;
    }

    std::shared_ptr<messages> detail::access::make_messages(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<messages>(new messages());
        auto& o = *self;
        for (const auto& item : data)
            if (item.type == lexis::response_type::fetch)
                if (const auto obj = create_object(item); obj && obj->type() == object::t_message)
                    o.items_.push_back(std::static_pointer_cast<message>(obj));
        return self;
    }
}
