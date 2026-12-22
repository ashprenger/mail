// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP result objects: data, JSON and building from the server answers (a domain group).
//

#include "objects_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::objects_helpers;

    // ---------------------------------------------------------------- object_capability

    json::object objects::capability::as_json() const {
        json::object content;
        content["standard"] = standard_;
        content["items"] = items_;
        content["values"] = extensions_;
        json::object result;
        result["CAPABILITY"] = std::move(content);
        return result;
    }

    std::string objects::capability::standard() const {
        return standard_;
    }

    bool objects::capability::has(const std::string& name) const {
        return names_set_.contains(name);
    }

    std::optional<std::string> objects::capability::value(const std::string& name) const {
        if (const auto it = extensions_.find(name); it != extensions_.end())
            return it->second;
        return std::nullopt;
    }

    // ---------------------------------------------------------------- object_enabled

    json::object enabled::as_json() const {
        json::object result;
        result["ENABLED"] = items_;

        return result;
    }

    // ---------------------------------------------------------------- object_flags

    json::object flags::as_json() const {
        static constexpr std::string_view names[] = {"\\Seen", "\\Answered", "\\Flagged", "\\Deleted", "\\Draft", "\\Recent", "\\*"};
        json::object content;
        content["flags"] = set_ | std::views::transform([](const auto item) { return names[item]; });
        content["keywords"] = keywords_;
        json::object result;
        result[type() == t_permanent_flags ? "PERMANENTFLAGS" : "FLAGS"] = std::move(content);
        return result;
    }

    std::unordered_set<std::string>& flags::keywords() {
        return keywords_;
    }

    bool flags::contains_keyword(const std::string& keyword) const {
        return keywords_.contains(keyword);
    }


    // ---------------------------------------------------------------- object_id

    json::object id::as_json() const {
        json::object result;
        result["ID"] = map_;
        return result;
    }

    std::optional<std::string> id::value(const id_field field) const {
        return value(std::string(id_field_name(field)));
    }

    std::optional<std::string> id::value(const std::string& field) const {
        if (const auto it = map_.find(field); it != map_.end())
            return it->second;
        return std::nullopt;
    }


    std::shared_ptr<objects::capability> detail::access::make_capability_words(const std::vector<std::string>& words) {
        const auto self = std::shared_ptr<objects::capability>(new objects::capability());
        auto& o = *self;
        if (words.empty()) return self;
        o.standard_ = words.front();
        for (auto it = words.begin() + 1; it != words.end(); ++it) {
            if (const auto pos = it->find('='); pos != std::string::npos) {
                auto key = it->substr(0, pos);
                o.items_.emplace_back(key);
                o.names_set_.emplace(key);
                o.names_set_.emplace(*it);      // has("THREAD=REFERENCES"): a key may have several values
                o.extensions_.emplace(std::move(key), it->substr(pos + 1));
            } else {
                o.items_.emplace_back(*it);
                o.names_set_.emplace(*it);
            }
        }
        return self;
    }

    std::shared_ptr<objects::capability> detail::access::make_capability(const lexis::parsed& parsed) {
        const auto* words = parsed.get_if<std::vector<std::string>>(lexis::arg_t::words);
        if (!words || words->empty()) throw std::invalid_argument("Invalid CAPABILITY.");
        return make_capability_words(*words);
    }

    std::shared_ptr<enabled> detail::access::make_enabled(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<enabled>(new enabled());
        auto& o = *self;
        if (const auto* words = parsed.get_if<std::vector<std::string>>(lexis::arg_t::words))
            o.items_ = *words;
        return self;
    }

    std::shared_ptr<flags> detail::access::make_flags(const object::object_t object_type, const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<flags>(new flags(object_type));
        auto& o = *self;
        const auto* names = parsed.get_if<std::vector<std::string>>(lexis::arg_t::string_list);
        if (!names) throw std::invalid_argument("Invalid FLAGS.");

        for (const auto& name : *names) {
            if (const auto system = system_flag(name))
                o.set_.emplace(*system);
            else
                o.keywords_.emplace(name);
        }
        return self;
    }


    std::shared_ptr<id> detail::access::make_id(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<id>(new id());
        auto& o = *self;
        const auto* pairs = parsed.get_if<std::vector<lexis::name_value>>(lexis::arg_t::pair_list);
        if (!pairs) throw std::invalid_argument("Invalid ID.");

        for (const auto& pair : *pairs)
            if (pair.value) o.map_.emplace(pair.name, *pair.value);
        return self;
    }

    // ---------------------------------------------------------------- object_uidplus

    std::optional<uint64_t> uidplus::appended_uid() const {
        if (!appended_ || !appended_->valid()) return std::nullopt;
        const auto text = appended_->text();
        if (text.empty() || text.find(':') != std::string::npos || text.find(',') != std::string::npos) return std::nullopt;
        uint64_t value = 0;
        const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
        return ec == std::errc{} && ptr == text.data() + text.size() ? std::optional<uint64_t>(value) : std::nullopt;
    }

    json::object uidplus::as_json() const {
        json::object content;
        if (uid_validity_) content["uid_validity"] = *uid_validity_;
        if (appended_) content["appended"] = appended_->text();
        if (source_) content["source"] = source_->text();
        if (destination_) content["destination"] = destination_->text();
        json::object result;
        result["UIDPLUS"] = std::move(content);
        return result;
    }

    void detail::access::merge_uidplus(uidplus& into, const uidplus& from) {
        if (!into.uid_validity_) into.uid_validity_ = from.uid_validity_;
        if (from.appended_) into.appended_ = into.appended_ ? (*into.appended_ | *from.appended_) : from.appended_;
        if (from.source_) into.source_ = into.source_ ? (*into.source_ | *from.source_) : from.source_;
        if (from.destination_) into.destination_ = into.destination_ ? (*into.destination_ | *from.destination_) : from.destination_;
    }

    std::shared_ptr<uidplus> detail::access::make_uidplus(const std::vector<lexis::parsed>& data, const lexis::parsed& status) {
        const auto self = std::shared_ptr<uidplus>(new uidplus());
        auto& o = *self;
        const auto parse_set = [](const std::string& text) {
            std::vector<std::pair<uint64_t, uint64_t>> ranges;
            read_set(text, [&ranges](const uint64_t first, const uint64_t last) { ranges.emplace_back(first, last); });
            return message_set::from_uids(ranges);
        };
        const auto number = [](const std::string& text) -> std::optional<uint64_t> {
            uint64_t value = 0;
            const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
            return ec == std::errc{} && ptr == text.data() + text.size() ? std::optional<uint64_t>(value) : std::nullopt;
        };
        const auto apply = [&](const lexis::parsed& line) {
            const auto* code = line.get_if<lexis::text_code>(lexis::arg_t::resp_text_code);
            if (!code) return;
            if (code->name == "APPENDUID" && code->args.size() >= 2) {
                if (const auto value = number(code->args[0])) o.uid_validity_ = *value;
                o.appended_ = parse_set(code->args[1]);
            } else if (code->name == "COPYUID" && code->args.size() >= 3) {
                if (const auto value = number(code->args[0])) o.uid_validity_ = *value;
                o.source_ = parse_set(code->args[1]);
                o.destination_ = parse_set(code->args[2]);
            }
        };
        apply(status);
        for (const auto& item : data) apply(item);
        return self;
    }

    // ---------------------------------------------------------------- object_language / object_convert

    const std::vector<std::string>& languages::tags() const {
        return tags_;
    }

    bool languages::empty() const {
        return tags_.empty();
    }

    std::size_t languages::size() const {
        return tags_.size();
    }

    std::optional<std::string> languages::active() const {
        return tags_.size() == 1 ? std::optional<std::string>(tags_.front()) : std::nullopt;
    }

    std::vector<std::string> languages::available() const {
        return tags_.size() > 1 ? tags_ : std::vector<std::string>{};
    }

    json::object languages::as_json() const {
        json::object result;
        result["LANGUAGE"] = tags_;
        return result;
    }

    json::object conversions::as_json() const {
        json::object result;
        result["CONVERSIONS"] = items_ | std::views::transform([](const conversion_info& item) {
            json::object one;
            one["source"] = item.source_type;
            one["target"] = item.target_type;
            one["parameters"] = item.parameters;
            return one;
        });
        return result;
    }

    json::object converted::as_json() const {
        json::object result;
        result["CONVERTED"] = messages_ | std::views::transform([](const converted_message& msg) {
            json::object one;
            one["number"] = msg.number;
            if (msg.uid) one["uid"] = *msg.uid;
            one["values"] = msg.values | std::views::transform([](const converted_value& value) {
                json::object item;
                item["item"] = value.item;
                if (value.size) item["size"] = *value.size;
                if (value.data) item["data"] = *value.data;
                if (!value.types.empty()) item["types"] = value.types;
                if (value.error) item["error"] = *value.error;
                return item;
            });
            return one;
        });
        return result;
    }

    json::object comparator::as_json() const {
        json::object result;
        result["COMPARATOR"] = json::object{
            {"active", active_},
            {"available", available_}
        };
        return result;
    }

    std::shared_ptr<comparator> detail::access::make_comparator(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<comparator>(new comparator());
        auto& o = *self;
        if (const auto* active = parsed.get_if<std::string>(lexis::arg_t::string)) o.active_ = *active;
        if (const auto* list = parsed.get_if<std::vector<std::string>>(lexis::arg_t::string_list)) o.available_ = *list;
        return self;
    }

    json::object list_rights::as_json() const {
        auto groups = json::value::empty_array();
        for (const auto& group : groups_) groups.emplace_back(rights_to_text(group));
        json::object content;
        content["folder"] = folder_;
        content["identifier"] = identifier_;
        content["required"] = rights_to_text(required_);
        content["groups"] = std::move(groups);
        json::object result;
        result["LISTRIGHTS"] = std::move(content);
        return result;
    }

    std::shared_ptr<list_rights> detail::access::make_list_rights(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<list_rights>(new list_rights());
        auto& o = *self;
        if (const auto* folder = parsed.get_if<std::string>(lexis::arg_t::mailbox)) o.folder_ = *folder;
        if (const auto* identifier = parsed.get_if<std::string>(lexis::arg_t::string)) o.identifier_ = *identifier;
        const auto* words = parsed.get_if<std::vector<std::string>>(lexis::arg_t::words);
        if (!words || words->empty()) throw std::invalid_argument("Invalid LISTRIGHTS.");
        o.required_ = rights_from_text(words->front());
        for (auto it = words->begin() + 1; it != words->end(); ++it)
            o.groups_.push_back(rights_from_text(*it));
        return self;
    }

    std::shared_ptr<languages> detail::access::make_languages(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<languages>(new languages());
        auto& o = *self;
        if (const auto* tags = parsed.get_if<std::vector<std::string>>(lexis::arg_t::string_list)) o.tags_ = *tags;
        return self;
    }

    std::shared_ptr<conversions> detail::access::make_conversions(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<conversions>(new conversions());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::conversion) continue;
            const auto* source = item.get_if<std::string>(lexis::arg_t::string, 0);
            const auto* target = item.get_if<std::string>(lexis::arg_t::string, 1);
            if (!source || !target) continue;
            conversion_info info;
            info.source_type = *source;
            info.target_type = *target;
            if (const auto* params = item.get_if<std::vector<std::string>>(lexis::arg_t::string_list))
                info.parameters = *params;
            o.items_.push_back(std::move(info));
        }
        return self;
    }

    std::shared_ptr<converted> detail::access::make_converted(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<converted>(new converted());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::converted) continue;
            const auto* number = item.get_if<uint64_t>(lexis::arg_t::nz_number);
            const auto* attrs = item.get_if<lexis::convert_data>(lexis::arg_t::convert_att_list);
            if (!number || !attrs) continue;
            converted_message msg;
            msg.number = *number;
            msg.uid = attrs->uid;
            for (const auto& value : attrs->values) {
                converted_value one;
                one.item = value.item;
                one.size = value.size;
                one.data = value.data;
                one.types = value.types;
                one.error = value.error;
                msg.values.push_back(std::move(one));
            }
            o.messages_.push_back(std::move(msg));
        }
        return self;
    }
}
