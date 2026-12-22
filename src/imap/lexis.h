// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 16.11.2026.
//

#ifndef ASHPRENGER_MAIL_IMAP_LEXIS_H
#define ASHPRENGER_MAIL_IMAP_LEXIS_H

#include <cctype>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace ashprenger::mail::imap::lexis {
    // ======================================================================
    // Lexical tree
    // ======================================================================

    // A node of a server response line. The lexer does not interpret words: whether a word is a
    // keyword, a mailbox name or a flag is decided later by the parser, according to its position.
    struct node {
        enum node_t {
            t_atom,     // unquoted word (text)
            t_string,   // quoted string or literal (text)
            t_list,     // ( ... )
            t_code,     // [ ... ]
            t_offset,   // < ... >
            t_nil,      // NIL
            t_number    // unquoted sequence of digits that fits into uint64_t (text and number)
        };

        node_t type {t_nil};
        std::string text;               // t_atom, t_string, t_number
        uint64_t number {0};            // t_number
        std::vector<node> children;     // t_list, t_code, t_offset

        // atom, string or number: a node that has text
        [[nodiscard]] bool is_text() const { return type == t_atom || type == t_string || type == t_number; }
        [[nodiscard]] bool is_group() const { return type == t_list || type == t_code || type == t_offset; }

        [[nodiscard]] const std::string& as_string() const { return text; }
        [[nodiscard]] const std::vector<node>& as_list() const { return children; }
        [[nodiscard]] uint64_t as_uint64() const;
        [[nodiscard]] uint32_t as_uint32() const { return static_cast<uint32_t>(as_uint64()); }
    };

    typedef std::vector<node> line_t;
    typedef std::vector<std::shared_ptr<line_t>> response_t; // all lines of one server response

    // Case-insensitive comparison and upper-casing of ASCII text (IMAP keywords are case-insensitive)
    bool iequals(std::string_view a, std::string_view b);
    std::string upper(std::string_view text);

    // Size of a literal announced at the end of a line: "... {123}" or "... {123+}"
    std::optional<std::size_t> literal_size(std::string_view line);

    // Builds the tree of one response line in a single pass, without an intermediate token list.
    // A line can be fed in several parts because of literals:
    //     builder.feed("* 1 FETCH (BODY[TEXT] ");   // the part before "{123}"
    //     builder.literal(data);                    // 123 bytes of the literal
    //     builder.feed(")");                        // the rest of the line
    //     auto line = builder.finish();
    class line_builder {
        struct frame {
            node::node_t type;
            std::vector<node> items;
        };
        std::vector<frame> stack_; // stack_[0] is the line itself, the rest are open groups
        bool overflow_ {false};

        void add(node n) { stack_.back().items.push_back(std::move(n)); }
        void add_word(std::string_view word);
        void open(node::node_t type);
        void close(node::node_t type);
        void pop_group();

    public:
        line_builder();

        [[nodiscard]] bool overflow() const { return overflow_; }
        void feed(std::string_view fragment);       // a part of a line without CRLF
        void literal(std::string data);             // literal payload, becomes a t_string node
        std::shared_ptr<line_t> finish();           // closes open groups, returns the line, resets the builder
    };

    // Parses a complete line that contains no literals
    std::shared_ptr<line_t> parse_line(std::string_view line);

    // Text of the nodes starting from the second one, joined with spaces (human readable part of a status line)
    std::string user_message(const std::vector<node>& nodes);

    bool is_line_valid(const std::shared_ptr<line_t>& line,
        const std::vector<std::variant<node::node_t, std::unordered_set<node::node_t>>>& types);

    // Arguments joined with single spaces; empty arguments are skipped
    std::string concat(const std::vector<std::string>& args);

    // A string argument of a command: a quoted string ("a \"b\"") or, if the text has CR, LF or 8-bit characters,
    // a literal (see make_literal). Empty if the text cannot be sent at all (it contains NUL).
    std::optional<std::string> quote(std::string_view text);

    // A literal inside of the text of a command is kept as  NUL <size> NUL <data>  (NUL cannot be in the data of
    // a literal, so the mark is unambiguous). The connection turns it into "{size}" CRLF <data> when it sends the
    // command, see split_literals.
    constexpr char literal_mark = '\0';
    std::string make_literal(std::string_view data);

    // The names of the folders in the modified UTF-7 of RFC 3501, 5.1.3 (a server that has not enabled UTF8=ACCEPT
    // or IMAP4rev2 wants them so): a non-ASCII UTF-8 name is converted to modified UTF-7 and back, "&" <-> "&-".
    // A name that is not valid UTF-8 (or not valid modified UTF-7) is given back as it is.
    std::string encode_mailbox(std::string_view utf8);
    std::string decode_mailbox(std::string_view utf7);

    // True if the text of a command has a literal with 8-bit characters (SEARCH needs CHARSET UTF-8 then)
    bool has_8bit(std::string_view text);

    // How the server takes literals: each one after its "+" (synchronizing), all at once (LITERAL+, RFC 7888),
    // or at once up to 4096 bytes (LITERAL-)
    enum class literal_mode { sync, plus, minus };

    // A part of a command that is sent at once (CRLF is added by the sender). If wait is true, the part ends
    // with a synchronizing literal "{N}": the next part is sent after the "+" of the server.
    struct chunk {
        std::string text;
        bool wait {false};
    };

    // The text of a command with literal marks split into the parts that are sent
    std::vector<chunk> split_literals(std::string_view message, literal_mode mode);

    // True if the text can be sent as an atom (a word without spaces, quotes, parentheses and other specials)
    bool is_atom(std::string_view text);

    template <typename T>
    std::string options(const std::vector<T>& opts, const std::unordered_map<T,std::string_view>& opt_names, const std::string& group_name = "") {
        // "(A B)" or "GROUP (A B)"; empty if there are no options
        std::string result;
        if (!opts.empty()) {
            if (!group_name.empty()) result.append(group_name).append(" ");
            result.append("(");
            for (const auto& opt : opts)
                result.append(opt_names.at(opt)).append(" ");
            result.back() = ')';
        }
        return result;
    }

    // ======================================================================
    // Response parsing: a line is parsed into typed structures according to a table of rules
    // ======================================================================

    // Types of untagged server responses (* ...)
    enum class response_type {
        // status
        ok, no, bad, preauth, bye,
        // keyword
        capability, enabled, list, status, flags, esearch,
        // RFC 3501 only (obsolete in RFC 9051), kept for compatibility
        lsub, search,
        // numeric (* <number> KEYWORD ...)
        exists, expunge, fetch,
        recent, // RFC 3501 only
        // extensions
        namespace_, vanished, quota, quotaroot, acl, listrights, myrights, metadata, annotate, id, sort, thread,
        language, comparator, genurlauth, converted, conversion, filter, uidbatches
    };

    // Response argument types. Arguments are merged by how they are parsed and by the resulting C++ type.
    enum class arg_t {
        // simple
        text,           // the rest of the line as one string
        words,          // the rest of the line as separate words (CAPABILITY, ENABLED)
        number,         // number, modseq
        nz_number,      // non-zero number
        number_list,    // list of numbers
        string,         // atom, string, astring, nstring (NIL gives an empty value)
        mailbox,        // mailbox name
        string_list,    // parenthesized list of strings (flags, astrings, parts ...)
        uid_set,        // uid-set, sequence-set, uid ranges
        pair_list,      // list of name/value pairs (ID, METADATA, ACL ...)
        keyword,        // presence of a specific atom, see word()
        // structured
        resp_text_code, list_extended, status_att_list, msg_att_list, search_correlator,
        search_return_data_list, namespace_list, quota_resource_list, annotate_data_list, thread_tree_list, convert_att_list
    };

    // Rule argument. An optional argument may be missing from the response: it should be looked for,
    // but if it is not found, parsing continues with the next argument.
    struct arg {
        arg_t type;
        bool optional {false};
        std::string_view keyword_text {};       // keyword arguments only: the word to look for

        // ReSharper disable once CppNonExplicitConvertingConstructor
        constexpr arg(const arg_t type, const bool optional = false, const std::string_view keyword_text = {})
            : type(type), optional(optional), keyword_text(keyword_text) {}
    };

    // Marks an optional argument in the table: opt(arg_t::number), opt(word("UID"))
    constexpr arg opt(arg a) { a.optional = true; return a; }

    // Keyword argument: the word must be present (e.g. UID in ESEARCH)
    constexpr arg word(const std::string_view keyword_text) { return {arg_t::keyword, false, keyword_text}; }

    struct rule {
        response_type type;
        std::vector<arg> args;

        // Number of arguments that must be present in the response
        [[nodiscard]] std::size_t required() const;
    };

    // Case-insensitive hashing and comparison of keywords
    struct keyword_hash {
        std::size_t operator()(const std::string_view s) const {
            std::size_t h = 14695981039346656037ull;
            for (const char c : s) h = (h ^ static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(c)))) * 1099511628211ull;
            return h;
        }
    };
    struct keyword_equal {
        bool operator()(const std::string_view a, const std::string_view b) const { return iequals(a, b); }
    };
    using rule_map = std::unordered_map<std::string_view, rule, keyword_hash, keyword_equal>;

    // The key is the response keyword. For numeric responses (* <number> KEYWORD) it is the second node of the line,
    // and the number itself (the first rule argument) is in the first node.
    extern const rule_map rules;

    // ---- Parsed argument structures (no lexical nodes are kept after parsing) ----

    // Range of numbers: "5" is {5, 5}, "1:7" is {1, 7}. Used by uid_set.
    struct uid_range { uint64_t first {0}; uint64_t last {0}; };

    // resp_text_code: [NAME arg arg ...]. NAME is upper-cased, lists inside the code are flattened into args.
    struct text_code {
        std::string name;
        std::vector<std::string> args;
    };

    // status_att_list item: MESSAGES 5, UIDNEXT 7, MAILBOXID (id) ...
    struct status_att {
        std::string name;
        std::variant<uint64_t, std::string> value;
    };

    // list_extended: (OLDNAME (old)) and (CHILDINFO (opt ...))
    struct list_extension {
        std::optional<std::string> old_name;
        std::vector<std::string> child_info;
    };

    // search_correlator: (TAG "x" [MAILBOX "m" UIDVALIDITY n])
    struct correlator {
        std::string tag;
        std::optional<std::string> mailbox;
        std::optional<uint64_t> uid_validity;
    };

    // search_return_data_list item: MIN 1, MAX 9, COUNT 4, ALL 1:3,5 ...
    struct search_return_item {
        std::string name;
        std::variant<uint64_t, std::string> value;
    };

    // namespace_list item: ("prefix" "delimiter"); an empty list means NIL
    struct namespace_entry {
        std::string prefix;
        std::optional<std::string> delimiter;
    };

    // quota_resource_list item: STORAGE 10 512
    struct quota_resource {
        std::string name;
        uint64_t usage {0};
        uint64_t limit {0};
    };

    // pair_list item: name and its value (ACL identifier/rights, METADATA entry/value, ID field/value).
    // An empty value means NIL.
    struct name_value {
        std::string name;
        std::optional<std::string> value;
    };

    // annotate_data_list item: entry with its attribute/value pairs
    struct annotate_attribute {
        std::string name;
        std::optional<std::string> value;
    };
    struct annotate_data {
        std::string entry;
        std::vector<annotate_attribute> attributes;
    };

    // converted_value of CONVERTED response: BINARY[...] data, BINARY.SIZE n, AVAILABLECONVERSIONS (...), ...
    struct convert_value {
        std::string item;                       // "BINARY[2]", "BINARY.SIZE[2]", ...
        std::optional<uint64_t> size;
        std::optional<std::string> data;
        std::vector<std::string> types;
        std::optional<std::string> error;
    };
    struct convert_data {
        std::optional<uint64_t> uid;
        std::vector<convert_value> values;
    };

    // thread_tree_list node: a message number with nested branches; number is empty for a group
    struct thread_node {
        std::optional<uint64_t> number;
        std::vector<thread_node> children;
    };

    // FETCH message data
    struct address {
        std::optional<std::string> name, route, mailbox, host;
    };
    struct envelope {
        std::optional<std::string> date, subject, in_reply_to, message_id;
        std::vector<address> from, sender, reply_to, to, cc, bcc;
    };
    struct body_parameter {
        std::string name;
        std::string value;
    };
    struct body_part {
        std::string type;                       // "TEXT"; empty for multipart
        std::string subtype;                    // "PLAIN", "MIXED" ...
        std::vector<body_parameter> parameters;
        std::optional<std::string> id, description, encoding;
        std::optional<uint64_t> size, lines;
        std::vector<body_part> parts;           // children of a multipart
        // Content-Disposition from the extension data: "ATTACHMENT", "INLINE" ...; with its parameters (FILENAME)
        std::optional<std::string> disposition;
        std::vector<body_parameter> disposition_parameters;
    };
    struct body_section {
        std::string section;                    // "HEADER", "1.2", "" for the whole message ...
        std::optional<uint64_t> origin;         // <origin> of a partial fetch
        std::optional<std::string> data;        // NIL means no data
        bool binary {false};                    // BINARY[...] / BINARY.PEEK[...]
        bool size_only {false};                 // BINARY.SIZE[...]
        std::optional<uint64_t> size;           // the value of BINARY.SIZE[...]
    };
    // msg_att_list: all data items of one FETCH response; absent items stay empty
    struct msg_att {
        std::optional<std::vector<std::string>> flags;
        std::optional<uint64_t> uid, size, modseq;
        std::optional<std::string> internal_date;
        std::optional<std::string> savedate, emailid, threadid, preview, snippet;
        std::optional<envelope> env;
        std::optional<body_part> body_structure;
        std::vector<body_section> sections;
        std::vector<annotate_data> annotations;
    };

    // Value of a single argument. The stored type depends on arg_t:
    //   monostate                  - optional argument is absent (or NIL)
    //   bool                       - keyword (false when an optional keyword is absent)
    //   uint64_t                   - number, nz_number
    //   std::string                - text, string, mailbox
    //   vector<std::string>        - words, string_list
    //   vector<uint64_t>           - number_list
    //   vector<uid_range>          - uid_set
    //   vector<name_value>         - pair_list
    //   text_code                  - resp_text_code
    //   vector<status_att>         - status_att_list
    //   list_extension             - list_extended
    //   correlator                 - search_correlator
    //   vector<search_return_item> - search_return_data_list
    //   shared_ptr<msg_att>        - msg_att_list (boxed: it is by far the largest value)
    //   vector<namespace_entry>    - namespace_list
    //   vector<quota_resource>     - quota_resource_list
    //   vector<annotate_data>      - annotate_data_list
    //   vector<thread_node>        - thread_tree_list
    using value_t = std::variant<std::monostate, bool, uint64_t, std::string,
        std::vector<std::string>, std::vector<uint64_t>, std::vector<uid_range>, std::vector<name_value>,
        text_code, std::vector<status_att>, list_extension, correlator,
        std::vector<search_return_item>, std::shared_ptr<msg_att>, std::vector<namespace_entry>,
        std::vector<quota_resource>, std::vector<annotate_data>, std::vector<thread_node>, convert_data>;

    // Parsed response: type and argument values.
    // args matches rule::args by index and has the same size.
    // Arguments can be accessed by slot index or by argument type (and its occurrence number, because
    // a type may repeat in a rule, e.g. namespace_list x3).
    struct parsed {
        response_type type;
        std::vector<value_t> args;
        const rule* definition {nullptr};       // the rule the response was parsed with

        // True if the response is consistent with its rule: sizes match, every slot holds the type
        // declared by the rule, and all required arguments are present.
        [[nodiscard]] bool valid() const;

        // Slot index of the nth argument of the given type; empty if the rule has no such argument.
        [[nodiscard]] std::optional<std::size_t> slot(arg_t arg_type, std::size_t nth = 0) const;

        // True if the argument exists and has a value (is not absent or NIL).
        [[nodiscard]] bool has(std::size_t n) const;
        [[nodiscard]] bool has(arg_t arg_type, std::size_t nth = 0) const;

        // Checked access: nullptr if there is no such slot, the value is absent or the type T is wrong.
        template <typename T>
        [[nodiscard]] const T* get_if(const std::size_t n) const {
            return n < args.size() ? std::get_if<T>(&args[n]) : nullptr;
        }
        template <typename T>
        [[nodiscard]] const T* get_if(const arg_t arg_type, const std::size_t nth = 0) const {
            const auto n = slot(arg_type, nth);
            return n ? get_if<T>(*n) : nullptr;
        }

        // Throwing access: std::out_of_range - no such slot, std::logic_error - the value is absent,
        // std::bad_variant_access - the value has another type.
        template <typename T>
        [[nodiscard]] const T& get(const std::size_t n) const {
            if (n >= args.size()) throw std::out_of_range("No such argument.");
            if (!has(n)) throw std::logic_error("Argument is absent.");
            return std::get<T>(args[n]);
        }
        template <typename T>
        [[nodiscard]] const T& get(const arg_t arg_type, const std::size_t nth = 0) const {
            const auto n = slot(arg_type, nth);
            if (!n) throw std::out_of_range("No such argument.");
            return get<T>(*n);
        }
    };

    // Numeric response: the number precedes the keyword
    bool numbered(response_type type);

    // Finds the rule for a response line (without the leading '*'). nullptr means the response type is unknown.
    // Keywords are matched case-insensitively.
    const rule* find(const line_t& line);

    // Parses a response line (without the leading '*') into a typed structure according to the rules table.
    // Empty result: unknown response type or the line does not match its rule (a required argument is
    // missing or has a wrong type). Extra trailing nodes are ignored.
    std::optional<parsed> parse(const line_t& line);
    std::optional<parsed> parse(const std::shared_ptr<line_t>& line);
}

#endif //ASHPRENGER_MAIL_IMAP_LEXIS_H
