// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 29.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_FOLDER_PATH_H
#define ASHPRENGER_MAIL_IMAP_FOLDER_PATH_H

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace ashprenger::mail::imap {
    class folder_node;
    class folder_status;
    namespace objects { class folder; }

    class folder_path {
        char separator_;
        std::string path_;

    public:
        folder_path() : separator_('/') {}
        explicit folder_path(std::string path, char separator = '/')
            : separator_(separator), path_(std::move(path)) {}

        [[nodiscard]] char separator() const { return separator_; }
        [[nodiscard]] const std::string& name() const { return path_; }
        [[nodiscard]] operator const std::string&() const { return path_; }
    };

    // A folder as an argument of a command: either its full name or a node of the folder tree (folder_node), including
    // the root node that LIST returns (is_root()). The full path of the node is taken, so a node of any depth can be used.
    // A relative name is appended to a node (or to the root) with child() or operator/:
    //     command::create(conn, *node / "Archive", cb)      // "parent/Archive"
    class folder_ref {
        std::string path_;
        char separator_ {'/'};
        bool root_ {false};

    public:
        folder_ref() = default;
        folder_ref(const char* path) : path_(path ? path : "") {}
        folder_ref(std::string path, char separator = '/') : path_(std::move(path)), separator_(separator) {}
        folder_ref(std::string_view path, char separator = '/') : path_(path), separator_(separator) {}

        folder_ref(const folder_path& path);
        folder_ref(const folder_node& node);
        folder_ref(const std::shared_ptr<folder_node>& node);
        folder_ref(const folder_status& status);
        folder_ref(const objects::folder& folder);

        // The full name of the folder (UTF-8)
        [[nodiscard]] const std::string& name() const { return path_; }
        [[nodiscard]] const std::string& str() const { return path_; }
        [[nodiscard]] operator const std::string&() const { return path_; }
        [[nodiscard]] char separator() const { return separator_; }
        // The folder_ref is the root of the folder tree (an empty path: its children are top-level folders)
        [[nodiscard]] bool is_root() const { return root_; }

        // The full name of a child of the folder: "parent/child" for a node, "child" for the root.
        // A name that starts with the separator is taken as a full name.
        [[nodiscard]] folder_ref child(std::string_view name) const;
    };

    inline folder_ref operator/(const folder_ref& parent, const std::string_view name) {
        return parent.child(name);
    }

    inline folder_ref operator/(const folder_ref& parent, const char* name) {
        return parent.child(name ? std::string_view(name) : std::string_view());
    }
}
#endif //ASHPRENGER_MAIL_IMAP_FOLDER_PATH_H
