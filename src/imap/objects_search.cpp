// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP result objects: data, JSON and building from the server answers (a domain group).
//

#include "objects_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::objects_helpers;

    // ---------------------------------------------------------------- object_found

    json::object found::as_json() const {
        json::object result;
        result["FOUND"] = *this;
        if (tag_) result["TAG"] = *tag_;
        if (uid_flag_) result["UID"] = true;
        if (min_) result["MIN"] = *min_;
        if (max_) result["MAX"] = *max_;
        if (count_) result["COUNT"] = *count_;
        if (!partials_.empty())
            result["PARTIAL"] = partials_ | std::views::transform([](const partial_slice& slice) {
                json::object item;
                item["range"] = std::to_string(slice.first) + ":" + std::to_string(slice.last);
                std::vector<uint64_t> numbers;
                for (const auto& [first, last] : slice.ranges)
                    for (uint64_t n = first; n <= last && numbers.size() < 100000; ++n) numbers.push_back(n);
                item["found"] = std::move(numbers);
                return item;
            });
        return result;
    }


    // ---------------------------------------------------------------- object_threads

    json::object threads::as_json() const {
        json::object result;
        result["THREADS"] = items_ | std::views::transform(thread_to_json);
        return result;
    }


    std::shared_ptr<found> detail::access::make_found(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<found>(new found());
        auto& o = *self;
        if (parsed.type == lexis::response_type::search || parsed.type == lexis::response_type::sort) {
            const auto* numbers = parsed.get_if<std::vector<uint64_t>>(lexis::arg_t::number_list);
            if (!numbers) throw std::invalid_argument("Invalid SEARCH.");
            for (const auto number : *numbers) o.add(number, number);
            return self;
        }
        if (parsed.type != lexis::response_type::esearch) return self;

        if (const auto* corr = parsed.get_if<lexis::correlator>(lexis::arg_t::search_correlator);
            corr && !corr->tag.empty()) o.tag_ = corr->tag;
        if (const auto* uid = parsed.get_if<bool>(lexis::arg_t::keyword); uid && *uid) o.uid_flag_ = true;

        const auto number_of = [](const lexis::search_return_item& item) -> std::optional<uint64_t> {
            if (const auto* number = std::get_if<uint64_t>(&item.value)) return *number;
            const auto& text = std::get<std::string>(item.value);
            uint64_t value = 0;
            const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
            return ec == std::errc{} && ptr == text.data() + text.size() ? std::optional<uint64_t>(value) : std::nullopt;
        };

        if (const auto* returned = parsed.get_if<std::vector<lexis::search_return_item>>(lexis::arg_t::search_return_data_list))
            for (const auto& item : *returned) {
                const auto name = lexis::upper(item.name);
                if (name == "ALL") {
                    if (const auto* number = std::get_if<uint64_t>(&item.value))
                        o.add(*number, *number);      // a single message is a number, not a set
                    else
                        read_set(std::get<std::string>(item.value), [&o](const uint64_t first, const uint64_t last) { o.add(first, last); });
                } else if (name == "MIN") {
                    if (const auto value = number_of(item)) o.min_ = *value;
                } else if (name == "MAX") {
                    if (const auto value = number_of(item)) o.max_ = *value;
                } else if (name == "COUNT") {
                    if (const auto value = number_of(item)) o.count_ = *value;
                } else if (name == "PARTIAL") {
                    if (!std::holds_alternative<std::string>(item.value)) continue;
                    std::string_view text = std::get<std::string>(item.value);
                    if (text.starts_with('(')) text.remove_prefix(1);
                    if (text.ends_with(')')) text.remove_suffix(1);
                    const auto space = text.find(' ');
                    const auto range_text = text.substr(0, space);
                    const auto found_text = space == std::string_view::npos ? std::string_view() : text.substr(space + 1);
                    found::partial_slice slice;
                    read_set(range_text, [&slice](const uint64_t first, const uint64_t last) {
                        slice.first = first;
                        slice.last = last;
                    });
                    if (slice.last < slice.first) continue;
                    read_set(found_text, [&o, &slice](const uint64_t first, const uint64_t last) {
                        o.add(first, last);
                        slice.ranges.emplace_back(first, last);
                    });
                    o.partials_.push_back(std::move(slice));
                }
            }
        return self;
    }

    std::shared_ptr<found> detail::access::make_found_answer(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<found>(new found());
        bool any = false;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::search && item.type != lexis::response_type::esearch
                && item.type != lexis::response_type::sort) continue;
            const auto obj = create_object(item);
            if (!obj || obj->type() != object::t_found) continue;
            const auto one = std::static_pointer_cast<found>(obj);
            any = true;
            if (one->tag_) self->tag_ = one->tag_;
            if (one->uid_flag_) self->uid_flag_ = true;
            if (one->min_) self->min_ = one->min_;
            if (one->max_) self->max_ = one->max_;
            if (one->count_) self->count_ = one->count_;
            for (const auto& [first, last] : one->ranges_) self->add(first, last);
            for (const auto& slice : one->partials_) self->partials_.push_back(slice);
        }
        return any ? self : nullptr;
    }

    std::shared_ptr<threads> detail::access::make_threads(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<threads>(new threads());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::thread) continue;
            if (const auto* trees = item.get_if<std::vector<lexis::thread_node>>(lexis::arg_t::thread_tree_list))
                for (const auto& tree : *trees)
                    o.items_.push_back(convert_thread(tree));
        }
        return self;
    }
}
