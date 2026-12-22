// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 07.12.2026.
//

#ifndef ASHPRENGER_MAIL_OBJECT_FOLDER_NODE_HPP
#define ASHPRENGER_MAIL_OBJECT_FOLDER_NODE_HPP

#include <memory>
#include <optional>
#include <string>
#include <unordered_set>

#include <ashprenger/containers/vector.hpp>
#include <ashprenger/containers/unordered_set.hpp>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/folder_path.h>
#include <ashprenger/mail/imap/object.h>

namespace ashprenger::mail::imap {
    class my_rights;
    class metadata;

    // One folder of the tree. The object is a node: it is a container of its subfolders (folder_node), so it can be
    // iterated directly. The answer of LIST / LSUB is the root node (is_root() == true, an empty name) whose children
    // are the top-level folders:
    //     for (const auto& folder : *root)          // top-level folders
    //         for (const auto& sub : *folder)       // its subfolders
    //             std::string name = *sub;          // the full name, e.g. "Archive/2024"
    // The attributes of the folder are available by the methods below and by attributes().
    class folder_node : public object, public vector<std::shared_ptr<folder_node>> {
        friend struct detail::access;

        char separator_ {'\0'};
        std::shared_ptr<folder_path> mailbox_;
        std::weak_ptr<folder_node> parent_;
        unordered_set<attribute::attribute_t> set_;
        bool synthetic_ {false};
        bool root_ {false};

        std::optional<std::string> old_name_;
        std::optional<std::unordered_set<list::opt::opt_t>> child_info_;
        std::shared_ptr<folder_status> status_;     // LIST-STATUS (RFC 5819)
        std::shared_ptr<my_rights> rights_;         // LIST-EXTENDED RETURN (MYRIGHTS)
        std::shared_ptr<metadata> metadata_;        // LIST-EXTENDED RETURN (METADATA (...))

        folder_node() : object(t_folder_node) {}

    public:
        // The folder can be opened: it exists and it is not only a container of other folders
        [[nodiscard]] bool selectable() const;
        [[nodiscard]] bool exists() const;
        // The server has told that there are subfolders, or the tree has children of the folder
        [[nodiscard]] bool has_children() const;
        // Subfolders can be created in the folder
        [[nodiscard]] bool can_have_children() const;
        [[nodiscard]] bool subscribed() const;
        // The server has marked the folder as "interesting" (e.g. it has new messages)
        [[nodiscard]] bool marked() const;
        // The folder is on a remote server
        [[nodiscard]] bool remote() const;
        [[nodiscard]] bool no_utf8() const;
        [[nodiscard]] bool utf8_only() const;

        // What the folder is meant for, purpose_t::none if nothing is told
        [[nodiscard]] purpose_t purpose() const;

        [[nodiscard]] bool contains(attribute::attribute_t attribute) const;
        [[nodiscard]] const unordered_set<attribute::attribute_t>& attributes() const;

        // The full name of the folder (UTF-8): the whole path from the root, e.g. "Archive/2024"
        [[nodiscard]] const std::string& name() const;
        [[nodiscard]] const std::string& str() const { return name(); }
        [[nodiscard]] operator const std::string&() const { return name(); }

        // The parent node of the tree; empty for a top-level folder
        [[nodiscard]] std::shared_ptr<folder_node> parent() const;
        // How deep the folder is in the tree: 0 for a top-level folder
        [[nodiscard]] std::size_t depth() const;
        // The node has been made by the library for a missing parent (the LIST answer has skipped it)
        [[nodiscard]] bool synthetic() const;
        // The root of the tree that LIST / LSUB returns: not a folder itself, its children are the top-level folders
        [[nodiscard]] bool is_root() const;

        // {"LIST": {"mailbox": "INBOX", "separator": "/", "attributes": [...], "old_name": "...", "child_info": [...]},
        //  "FOLDERS": [...]}   (FOLDERS is omitted when there are no subfolders; the root has only FOLDERS)
        [[nodiscard]] json::object as_json() const override;

        [[nodiscard]] char separator() const;
        [[nodiscard]] std::shared_ptr<folder_path> mailbox() const;

        [[nodiscard]] std::optional<std::string> old_name() const;
        [[nodiscard]] std::optional<std::unordered_set<list::opt::opt_t>> child_info() const;
        // The status of the folder returned by LIST-STATUS (RFC 5819); empty if it was not asked
        [[nodiscard]] std::shared_ptr<folder_status> status() const;
        // MYRIGHTS and METADATA returned by LIST-EXTENDED (RFC 5258); empty if they were not asked
        [[nodiscard]] std::shared_ptr<my_rights> rights() const;
        [[nodiscard]] std::shared_ptr<metadata> metadata() const;
    };

    // LIST (\attributes) "separator" mailbox [(OLDNAME ("old") CHILDINFO ("SUBSCRIBED"))]
}

#endif //ASHPRENGER_MAIL_OBJECT_FOLDER_NODE_HPP
