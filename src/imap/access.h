// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The library builds the public objects from the answers of the server and reaches their inner state through
// this struct: every public class has it as its only friend. The user never sees it.
//

#ifndef ASHPRENGER_MAIL_IMAP_ACCESS_H
#define ASHPRENGER_MAIL_IMAP_ACCESS_H

#include <memory>
#include <string>
#include <vector>

#include <ashprenger/mail/imap/connection.h>
#include <ashprenger/mail/imap/object.h>
#include <ashprenger/mail/imap/object_found.h>
#include <ashprenger/mail/imap/object_folder.h>

namespace ashprenger::mail::imap {
    class enabled; class flags; class folder_node; class folder_status; class id; class message; class namespaces;
    class my_rights; class messages; class quota; class acl; class metadata; class threads; class uidplus;
    class languages; class conversions; class converted; class comparator; class list_rights;
    namespace objects { class capability; }
}

#include "lexis.h"
#include <ashprenger/mail/imap/message_set.h>

namespace ashprenger::mail::imap::detail {
    class session;

    struct access {
        // The text of a set of messages and its parts (see message_set)
        static std::string str(const message_set& set) { return set.str(); }
        static std::vector<message_set> split(const message_set& set, const std::size_t max_length) { return set.split(max_length); }

        // The inner connection of the one the user has; nullptr for nullptr
        static std::shared_ptr<session> session_of(const std::shared_ptr<connection>& conn);
        static std::shared_ptr<session> session_of(const objects::folder& folder);

        // A simple object (capability, enabled, flags, folder_node ...) from one untagged response;
        // nullptr if the response is not of such a kind
        static std::shared_ptr<object> create_object(const lexis::parsed& parsed);
        // The object that a command returns, from all the untagged data and the tagged status line;
        // nullptr if objects of this type are not built
        static std::shared_ptr<object> create_object(object::object_t type, const std::shared_ptr<session>& session,
            const std::string& path, const std::vector<lexis::parsed>& data, const lexis::parsed& status);
        // SEARCH has found nothing (a server may say nothing at all then)
        static std::shared_ptr<found> empty_found();

        static std::shared_ptr<objects::capability> make_capability_words(const std::vector<std::string>& words);
        // Merges the parts of a COPY/MOVE split into several commands
        static void merge_uidplus(uidplus& into, const uidplus& from);

        // The folder takes the responses that the server has sent about it: untagged data and, optionally, the tagged
        // status line (its code carries READ-ONLY, UIDNEXT and so on). The notifications of the folder are called.
        static void update_folder(objects::folder& folder, const std::vector<lexis::parsed>& data, const lexis::parsed* status = nullptr);
        // The folder has been closed and cannot be used any more
        static void invalidate(objects::folder& folder);

    private:
        // Each of them throws std::invalid_argument if the response is wrong
        static std::shared_ptr<objects::capability> make_capability(const lexis::parsed& parsed);
        static std::shared_ptr<enabled> make_enabled(const lexis::parsed& parsed);
        static std::shared_ptr<flags> make_flags(object::object_t type, const lexis::parsed& parsed);
        static std::shared_ptr<folder_node> make_folder_node(const lexis::parsed& parsed);
        static std::shared_ptr<folder_status> make_folder_status(const lexis::parsed& parsed);
        static std::shared_ptr<found> make_found(const lexis::parsed& parsed);
        static std::shared_ptr<found> make_found_answer(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<id> make_id(const lexis::parsed& parsed);
        static std::shared_ptr<message> make_message(const lexis::parsed& parsed);
        static std::shared_ptr<namespaces> make_namespaces(const lexis::parsed& parsed);
        static std::shared_ptr<my_rights> make_my_rights(const lexis::parsed& parsed);

        static std::shared_ptr<folder_node> make_folder_root(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<messages> make_messages(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<quota> make_quota(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<acl> make_acl(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<metadata> make_metadata(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<threads> make_threads(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<uidplus> make_uidplus(const std::vector<lexis::parsed>& data, const lexis::parsed& status);
        static std::shared_ptr<languages> make_languages(const lexis::parsed& parsed);
        static std::shared_ptr<conversions> make_conversions(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<converted> make_converted(const std::vector<lexis::parsed>& data);
        static std::shared_ptr<comparator> make_comparator(const lexis::parsed& parsed);
        static std::shared_ptr<list_rights> make_list_rights(const lexis::parsed& parsed);

        static bool apply(objects::folder& folder, const lexis::parsed& item, std::vector<uint32_t>& expunged, std::vector<std::string>& alerts);
        static std::shared_ptr<objects::folder> make_folder(const std::shared_ptr<session>& session, const std::string& path,
            const std::vector<lexis::parsed>& data, const lexis::parsed* status);
    };
}

#endif //ASHPRENGER_MAIL_IMAP_ACCESS_H
