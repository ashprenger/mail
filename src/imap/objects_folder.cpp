// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP result objects: data, JSON and building from the server answers (a domain group).
//

#include "objects_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::objects_helpers;

    // ---------------------------------------------------------------- object_folder_node

    bool folder_node::selectable() const { return !root_ && !set_.contains(attribute::no_select) && !set_.contains(attribute::non_existent); }
    bool folder_node::exists() const { return !root_ && !set_.contains(attribute::non_existent); }
    bool folder_node::has_children() const { return set_.contains(attribute::has_children) || !items_.empty(); }
    bool folder_node::can_have_children() const { return !set_.contains(attribute::no_inferiors); }
    bool folder_node::subscribed() const { return set_.contains(attribute::subscribed); }
    bool folder_node::marked() const { return set_.contains(attribute::marked); }
    bool folder_node::remote() const { return set_.contains(attribute::remote); }
    bool folder_node::no_utf8() const { return set_.contains(attribute::no_utf8); }
    bool folder_node::utf8_only() const { return set_.contains(attribute::utf8_only); }

    bool folder_node::contains(const attribute::attribute_t attribute) const { return set_.contains(attribute); }
    const unordered_set<attribute::attribute_t>& folder_node::attributes() const { return set_; }

    purpose_t folder_node::purpose() const {
        static constexpr std::pair<attribute::attribute_t, purpose_t> table[] = {
            {attribute::all, purpose_t::all}, {attribute::archive, purpose_t::archive},
            {attribute::drafts, purpose_t::drafts}, {attribute::flagged, purpose_t::flagged},
            {attribute::important, purpose_t::important}, {attribute::inbox, purpose_t::inbox},
            {attribute::junk, purpose_t::junk}, {attribute::sent, purpose_t::sent},
            {attribute::trash, purpose_t::trash}, {attribute::memos, purpose_t::memos},
            {attribute::scheduled, purpose_t::scheduled}, {attribute::snoozed, purpose_t::snoozed}};
        for (const auto& [attr, value] : table)
            if (set_.contains(attr)) return value;
        return purpose_t::none;
    }

    const std::string& folder_node::name() const {
        static const std::string empty;
        return mailbox_ ? mailbox_->name() : empty;
    }

    std::shared_ptr<folder_node> folder_node::parent() const { return parent_.lock(); }

    std::size_t folder_node::depth() const {
        std::size_t result = 0;
        for (auto p = parent_.lock(); p; p = p->parent_.lock()) ++result;
        return result;
    }

    bool folder_node::synthetic() const { return synthetic_; }
    bool folder_node::is_root() const { return root_; }

    json::object folder_node::as_json() const {
        const auto attribute_name = [](const auto item) {
            for (const auto& [text, value] : attribute::type)
                if (value == item) return text;
            return std::string_view {};
        };
        json::object content;
        content["mailbox"] = name();
        if (separator_ != '\0') content["separator"] = std::string(1, separator_);
        content["attributes"] = set_ | std::views::transform(attribute_name)
            | std::views::filter([](const std::string_view text) { return !text.empty(); });
        if (old_name_) content["old_name"] = *old_name_;
        if (child_info_)
            content["child_info"] = *child_info_ | std::views::transform([](const auto item) { return list::opt::name.at(item); });
        json::object result;
        if (!root_) result["LIST"] = std::move(content);
        if (status_) {
            const auto status_json = status_->as_json();
            result["STATUS"] = status_json.at("STATUS");
        }
        if (rights_) result["MYRIGHTS"] = rights_->as_json().at("MYRIGHTS");
        if (metadata_) result["METADATA"] = metadata_->as_json().at("METADATA");
        if (!items_.empty())
            result["FOLDERS"] = items_ | std::views::transform([](const auto& item) { return item->as_json(); });
        return result;
    }

    char folder_node::separator() const { return separator_; }
    std::shared_ptr<folder_status> folder_node::status() const { return status_; }
    std::shared_ptr<my_rights> folder_node::rights() const { return rights_; }
    std::shared_ptr<metadata> folder_node::metadata() const { return metadata_; }
    std::shared_ptr<folder_path> folder_node::mailbox() const { return mailbox_; }
    std::optional<std::string> folder_node::old_name() const { return old_name_; }
    std::optional<std::unordered_set<list::opt::opt_t>> folder_node::child_info() const { return child_info_; }

    // ---------------------------------------------------------------- object_folder_status

    json::object folder_status::as_json() const {
        json::object content;
        content["mailbox"] = json::value(path_);
        for (const auto& [item, number] : map_) {
            content[internal::to_lower(status_item_name(item))] = json::value(number);
        }
        if (mailbox_id_) content["mailboxid"] = json::value(*mailbox_id_);
        json::object result;
        result["STATUS"] = std::move(content);
        return result;
    }

    std::string folder_status::path() const {
        return path_;
    }

    std::optional<status_value> folder_status::value(const status_item item) const {
        if (item == status_item::mailbox_id) {
            if (mailbox_id_) return status_value(*mailbox_id_);
            return std::nullopt;
        }
        if (const auto it = map_.find(item); it != map_.end())
            return status_value(it->second);
        return std::nullopt;
    }

    std::optional<std::string> folder_status::mailbox_id() const {
        return mailbox_id_;
    }

    namespace {
        std::optional<uint64_t> status_number(const folder_status& status, const status_item item) {
            const auto value = status.value(item);
            return value ? value->number() : std::nullopt;
        }
    }

    std::optional<uint64_t> folder_status::messages() const { return status_number(*this, status_item::messages); }
    std::optional<uint64_t> folder_status::recent() const { return status_number(*this, status_item::recent); }
    std::optional<uint64_t> folder_status::unseen() const { return status_number(*this, status_item::unseen); }
    std::optional<uint64_t> folder_status::uid_next() const { return status_number(*this, status_item::uid_next); }
    std::optional<uint64_t> folder_status::uid_validity() const { return status_number(*this, status_item::uid_validity); }
    std::optional<uint64_t> folder_status::highest_mod_seq() const { return status_number(*this, status_item::highest_mod_seq); }
    std::optional<uint64_t> folder_status::append_limit() const { return status_number(*this, status_item::append_limit); }

    // ---------------------------------------------------------------- object_metadata

    json::object metadata::as_json() const {
        json::object result;
        result["METADATA"] = map_;
        return result;
    }

    std::optional<std::string> metadata::value(const std::string& entry) const {
        if (const auto it = map_.find(entry); it != map_.end())
            return it->second;
        return std::nullopt;
    }

    // ---------------------------------------------------------------- object_namespaces

    json::object namespaces::as_json() const {
        const auto to_json = [](const std::vector<namespace_info>& list) {
            auto array = json::value::empty_array();
            for (const auto& entry : list) {
                json::object item;
                item["prefix"] = json::value(entry.prefix);
                if (entry.delimiter) item["delimiter"] = json::value(std::string(1, *entry.delimiter));
                array.emplace_back(std::move(item));
            }
            return array;
        };
        json::object content;
        content["personal"] = to_json(personal_);
        content["other_users"] = to_json(other_users_);
        content["shared"] = to_json(shared_);
        json::object result;
        result["NAMESPACE"] = std::move(content);
        return result;
    }

    const std::vector<namespace_info>& namespaces::personal() const { return personal_; }
    const std::vector<namespace_info>& namespaces::other_users() const { return other_users_; }
    const std::vector<namespace_info>& namespaces::shared() const { return shared_; }

    // ---------------------------------------------------------------- object_quota

    json::object quota::as_json() const {
        auto array = json::value::empty_array();
        for (const auto& item : items_) {
            json::object entry;
            entry["resource"] = json::value(internal::to_lower(quota_kind_name(item.kind)));
            entry["usage"] = json::value(item.usage);
            entry["limit"] = json::value(item.limit);
            array.emplace_back(std::move(entry));
        }
        json::object result;
        result["QUOTA"] = std::move(array);
        return result;
    }

    uint64_t quota::usage(const quota_kind kind) const {
        for (const auto& item : *this)
            if (item.kind == kind) return item.usage;
        return 0;
    }

    uint64_t quota::limit(const quota_kind kind) const {
        for (const auto& item : *this)
            if (item.kind == kind) return item.limit;
        return 0;
    }

    uint64_t quota::storage_usage() const { return usage(quota_kind::storage); }
    uint64_t quota::storage_limit() const { return limit(quota_kind::storage); }
    uint64_t quota::message_usage() const { return usage(quota_kind::message); }
    uint64_t quota::message_limit() const { return limit(quota_kind::message); }

    // ---------------------------------------------------------------- object_acl

    json::object acl::as_json() const {
        json::object content;
        for (const auto& [name, rights] : map_)
            content[name] = json::value(rights_to_text(rights));
        json::object result;
        result["ACL"] = std::move(content);
        return result;
    }

    json::object my_rights::as_json() const {
        json::object result;
        result["MYRIGHTS"] = json::value(rights_to_text(set_));
        return result;
    }

    std::shared_ptr<folder_node> detail::access::make_folder_node(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<folder_node>(new folder_node());
        auto& o = *self;
        const auto* attributes = parsed.get_if<std::vector<std::string>>(lexis::arg_t::string_list);
        const auto* name = parsed.get_if<std::string>(lexis::arg_t::mailbox);
        if (!attributes || !name) throw std::invalid_argument("Invalid LIST.");

        for (const auto& attribute_name : *attributes)
            for (const auto& [text, value] : attribute::type)
                if (lexis::iequals(attribute_name, text)) {
                    o.set_.emplace(value);
                    break;
                }

        // The separator is NIL for a flat hierarchy
        if (const auto* separator = parsed.get_if<std::string>(lexis::arg_t::string); separator && !separator->empty())
            o.separator_ = separator->front();
        o.mailbox_ = std::make_shared<folder_path>(*name, o.separator_);

        if (const auto* extension = parsed.get_if<lexis::list_extension>(lexis::arg_t::list_extended)) {
            o.old_name_ = extension->old_name;
            if (!extension->child_info.empty()) {
                o.child_info_.emplace();
                for (const auto& child : extension->child_info)
                    for (const auto& [text, value] : list::opt::type)
                        if (lexis::iequals(child, text)) {
                            o.child_info_->emplace(value);
                            break;
                        }
            }
        }
        return self;
    }

    namespace {
        // "A.B.C" with the separator '.' -> {"A", "B", "C"}; empty parts are skipped
        std::vector<std::string> split_folder_path(const std::string& name, const char separator) {
            std::vector<std::string> parts;
            if (separator == '\0') {
                parts.push_back(name);
                return parts;
            }
            std::size_t start = 0;
            while (start <= name.size()) {
                const auto pos = name.find(separator, start);
                const auto end = pos == std::string::npos ? name.size() : pos;
                if (end > start) parts.emplace_back(name, start, end - start);
                if (pos == std::string::npos) break;
                start = pos + 1;
            }
            return parts;
        }

        std::string canonical_folder_path(const std::string& name, const char separator) {
            const auto parts = split_folder_path(name, separator);
            std::string result;
            for (const auto& part : parts) {
                if (!result.empty()) result += separator;
                result += part;
            }
            return result;
        }
    }

    // The flat LIST / LSUB lines are turned into a tree by the separator of the server. A parent that the server
    // has not sent (the pattern has matched only its children) becomes a synthetic node. Two lines of the same
    // folder (e.g. several CHILDINFO matches) are merged into one node.
    std::shared_ptr<folder_node> detail::access::make_folder_root(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<folder_node>(new folder_node());
        self->root_ = true;
        auto& root = *self;
        root.mailbox_ = std::make_shared<folder_path>("", root.separator_);
        std::unordered_map<std::string, std::shared_ptr<folder_node>> index;
        bool separator_set = false;

        const auto merge_folder_node = [](folder_node& into, const folder_node& from) {
            for (const auto attr : from.set_) into.set_.emplace(attr);
            if (from.old_name_) into.old_name_ = from.old_name_;
            if (from.child_info_) {
                if (!into.child_info_) into.child_info_.emplace();
                for (const auto item : *from.child_info_) into.child_info_->insert(item);
            }
        };

        for (const auto& item : data) {
            if (item.type != lexis::response_type::list && item.type != lexis::response_type::lsub) continue;
            auto obj = create_object(item);
            if (!obj || obj->type() != object::t_folder_node) continue;
            const auto info = std::static_pointer_cast<folder_node>(obj);
            const char sep = info->separator_;
            if (!separator_set) {
                root.separator_ = sep;
                root.mailbox_ = std::make_shared<folder_path>("", sep);
                separator_set = true;
            }
            // LIST "" "" answers with the delimiter of the server and an empty name: it is the root itself
            if (info->name().empty()) {
                root.separator_ = sep;
                root.mailbox_ = std::make_shared<folder_path>("", sep);
                continue;
            }

            const auto parts = split_folder_path(info->name(), sep);
            if (parts.empty()) continue;

            std::shared_ptr<folder_node> parent;
            std::string prefix;
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (!prefix.empty()) prefix += sep;
                prefix += parts[i];
                const bool last = i + 1 == parts.size();
                const auto it = index.find(prefix);
                std::shared_ptr<folder_node> node;
                if (it != index.end()) {
                    node = it->second;
                    if (last) {
                        merge_folder_node(*node, *info);
                        node->synthetic_ = false;
                        node->mailbox_ = info->mailbox_;
                        node->separator_ = info->separator_;
                    }
                } else {
                    if (last) {
                        node = info;
                    } else {
                        node = std::shared_ptr<folder_node>(new folder_node());
                        node->separator_ = sep;
                        node->mailbox_ = std::make_shared<folder_path>(prefix, sep);
                        node->synthetic_ = true;
                    }
                    index.emplace(prefix, node);
                    if (parent) {
                        node->parent_ = parent;
                        parent->items_.push_back(node);
                    } else {
                        root.items_.push_back(node);
                    }
                }
                parent = node;
            }
        }

        const auto find_node = [&index](const std::string& name, const char separator) {
            auto it = index.find(canonical_folder_path(name, separator));
            if (it == index.end())
                for (auto found_it = index.begin(); found_it != index.end(); ++found_it)
                    if (found_it->second->name() == name) return found_it;
            return it;
        };
        // LIST-STATUS / LIST-EXTENDED: the STATUS, MYRIGHTS and METADATA lines of the same answer belong to the
        // folders of the tree
        for (const auto& item : data) {
            if (item.type == lexis::response_type::status) {
                const auto obj = create_object(item);
                if (!obj || obj->type() != object::t_folder_status) continue;
                const auto status = std::static_pointer_cast<folder_status>(obj);
                if (const auto it = find_node(status->path(), root.separator_); it != index.end())
                    it->second->status_ = status;
            } else if (item.type == lexis::response_type::myrights) {
                const auto* name = item.get_if<std::string>(lexis::arg_t::mailbox);
                if (!name) continue;
                if (const auto it = find_node(*name, root.separator_); it != index.end())
                    it->second->rights_ = make_my_rights(item);
            } else if (item.type == lexis::response_type::metadata) {
                const auto* name = item.get_if<std::string>(lexis::arg_t::mailbox);
                if (!name) continue;
                if (const auto it = find_node(*name, root.separator_); it != index.end()) {
                    const auto meta = make_metadata(std::vector<lexis::parsed>{item});
                    if (!it->second->metadata_) it->second->metadata_ = meta;
                    else for (const auto& [key, value] : meta->map_) it->second->metadata_->map_[key] = value;
                }
            }
        }
        return self;
    }

    std::shared_ptr<folder_status> detail::access::make_folder_status(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<folder_status>(new folder_status());
        auto& o = *self;
        const auto* name = parsed.get_if<std::string>(lexis::arg_t::mailbox);
        const auto* attributes = parsed.get_if<std::vector<lexis::status_att>>(lexis::arg_t::status_att_list);
        if (!name || !attributes) throw std::invalid_argument("Invalid STATUS.");
        o.path_ = *name;

        for (const auto& attribute : *attributes) {
            const auto item = status_item_from_text(attribute.name);
            if (!item) continue;    // an item that the library does not know
            if (const auto* number = std::get_if<uint64_t>(&attribute.value))
                o.map_.emplace(*item, *number);
            else if (*item == status_item::mailbox_id)
                o.mailbox_id_ = std::get<std::string>(attribute.value);
        }
        return self;
    }

    std::shared_ptr<metadata> detail::access::make_metadata(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<metadata>(new metadata());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::metadata) continue;
            const auto* pairs = item.get_if<std::vector<lexis::name_value>>(lexis::arg_t::pair_list);
            if (!pairs) continue;
            for (const auto& pair : *pairs)
                if (pair.value) o.map_[pair.name] = *pair.value;
        }
        return self;
    }

    std::shared_ptr<namespaces> detail::access::make_namespaces(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<namespaces>(new namespaces());
        auto& o = *self;
        std::vector<namespace_info>* const targets[] = {&o.personal_, &o.other_users_, &o.shared_};
        for (std::size_t nth = 0; nth < 3; ++nth) {
            const auto* entries = parsed.get_if<std::vector<lexis::namespace_entry>>(lexis::arg_t::namespace_list, nth);
            if (!entries) throw std::invalid_argument("Invalid NAMESPACE.");
            for (const auto& entry : *entries) {
                std::optional<char> delimiter;
                if (entry.delimiter && !entry.delimiter->empty()) delimiter = entry.delimiter->front();
                targets[nth]->push_back({entry.prefix, delimiter});
            }
        }
        return self;
    }

    std::shared_ptr<quota> detail::access::make_quota(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<quota>(new quota());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::quota) continue;
            const auto* resources = item.get_if<std::vector<lexis::quota_resource>>(lexis::arg_t::quota_resource_list);
            if (!resources) continue;
            for (const auto& resource : *resources)
                if (const auto kind = quota_kind_from_text(resource.name))
                    o.items_.push_back({*kind, resource.usage, resource.limit});
        }
        return self;
    }

    std::shared_ptr<acl> detail::access::make_acl(const std::vector<lexis::parsed>& data) {
        const auto self = std::shared_ptr<acl>(new acl());
        auto& o = *self;
        for (const auto& item : data) {
            if (item.type != lexis::response_type::acl) continue;
            const auto* pairs = item.get_if<std::vector<lexis::name_value>>(lexis::arg_t::pair_list);
            if (!pairs) continue;
            for (const auto& pair : *pairs)
                o.map_[pair.name] = rights_from_text(pair.value.value_or(""));
        }
        return self;
    }

    std::shared_ptr<my_rights> detail::access::make_my_rights(const lexis::parsed& parsed) {
        const auto self = std::shared_ptr<my_rights>(new my_rights());
        auto& o = *self;
        const auto* text = parsed.get_if<std::string>(lexis::arg_t::string);
        if (!text) throw std::invalid_argument("Invalid MYRIGHTS.");
        o.set_ = rights_from_text(*text);
        return self;
    }

    // ---------------------------------------------------------------- folder_ref

    folder_ref::folder_ref(const folder_path& path) : path_(path.name()), separator_(path.separator()) {}
    folder_ref::folder_ref(const folder_node& node)
        : path_(node.name()), separator_(node.separator()), root_(node.is_root()) {}
    folder_ref::folder_ref(const std::shared_ptr<folder_node>& node) {
        if (node) {
            path_ = node->name();
            separator_ = node->separator();
            root_ = node->is_root();
        }
    }
    folder_ref::folder_ref(const folder_status& status) : path_(status.path()) {}
    folder_ref::folder_ref(const objects::folder& folder) : path_(folder.path()) {}

    folder_ref folder_ref::child(const std::string_view name) const {
        if (name.empty()) return *this;
        const char sep = separator_ != '\0' ? separator_ : '/';
        if (name.front() == sep) return folder_ref(std::string(name), sep);
        if (path_.empty()) return folder_ref(std::string(name), separator_);
        std::string full = path_;
        if (full.back() != sep) full += sep;
        full.append(name);
        return folder_ref(std::move(full), separator_);
    }

}
