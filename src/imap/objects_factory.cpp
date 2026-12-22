// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// IMAP result objects: data, JSON and building from the server answers (a domain group).
//

#include "objects_internal.h"

namespace ashprenger::mail::imap {
    using namespace detail;
    using namespace detail::objects_helpers;

    // ---------------------------------------------------------------- building from the answers of the server
    std::shared_ptr<detail::session> detail::access::session_of(const std::shared_ptr<connection>& conn) {
        return conn ? conn->session_ : nullptr;
    }

    std::shared_ptr<detail::session> detail::access::session_of(const objects::folder& folder) {
        return folder.session_;
    }

    std::shared_ptr<found> detail::access::empty_found() {
        return std::shared_ptr<found>(new found());
    }

    std::shared_ptr<object> detail::access::create_object(const lexis::parsed& parsed) {
        using rt = lexis::response_type;
        return or_null([&]() -> std::shared_ptr<object> {
            switch (parsed.type) {
                case rt::capability: return make_capability(parsed);
                case rt::lsub:
                case rt::list: return make_folder_node(parsed);
                case rt::enabled: return make_enabled(parsed);
                case rt::id: return make_id(parsed);
                case rt::status: return make_folder_status(parsed);
                case rt::namespace_: return make_namespaces(parsed);
                case rt::search:
                case rt::esearch:
                case rt::sort: return make_found(parsed);
                case rt::fetch: return make_message(parsed);
                case rt::myrights: return make_my_rights(parsed);
                case rt::metadata: return make_metadata(std::vector<lexis::parsed>{parsed});
                case rt::language: return make_languages(parsed);
                case rt::conversion: return make_conversions(std::vector<lexis::parsed>{parsed});
                case rt::comparator: return make_comparator(parsed);
                case rt::listrights: return make_list_rights(parsed);
                case rt::flags: return make_flags(object::t_flags, parsed);
                default: return nullptr;
            }
        });
    }

    // The answer of a command is built from all its untagged lines. The objects of one line are found among them.
    std::shared_ptr<object> detail::access::create_object(const object::object_t type, const std::shared_ptr<session>& session,
        const std::string& path, const std::vector<lexis::parsed>& data, const lexis::parsed& status) {
        switch (type) {
            case object::t_folder: return make_folder(session, path, data, &status);
            case object::t_folder_node: return make_folder_root(data);
            case object::t_messages: return make_messages(data);
            case object::t_found: return make_found_answer(data);
            case object::t_quota: return make_quota(data);
            case object::t_acl: return make_acl(data);
            case object::t_metadata: return make_metadata(data);
            case object::t_threads: return make_threads(data);
            case object::t_uidplus: return make_uidplus(data, status);
            case object::t_languages: return make_languages(data.empty() ? status : data.back());
            case object::t_conversions: return make_conversions(data);
            case object::t_converted: return make_converted(data);
            case object::t_comparator: return make_comparator(data.empty() ? status : data.back());
            case object::t_list_rights: return make_list_rights(data.empty() ? status : data.back());
            default:
                for (const auto& item : data)
                    if (auto obj = create_object(item); obj && obj->type() == type)
                        return obj;
                return nullptr;
        }
    }
}
