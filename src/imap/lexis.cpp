// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Created by Alexander Shprenger on 10.12.2026.
//

#include "lexis.h"
#include "string_utils.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace ashprenger::mail::imap::lexis {
    // ======================================================================
    // Helpers
    // ======================================================================
    namespace {
        std::optional<uint64_t> to_u64(const std::string_view s) {
            uint64_t v = 0;
            const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
            if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
            return v;
        }
    }

    // ======================================================================
    // Lexer
    // ======================================================================
    bool iequals(const std::string_view a, const std::string_view b) {
        return internal::iequals(a, b);
    }

    std::string upper(const std::string_view text) {
        return internal::to_upper(text);
    }

    uint64_t node::as_uint64() const {
        if (type == t_number) return number;
        if (const auto v = to_u64(text)) return *v;
        throw std::invalid_argument("Not a number.");
    }

    std::optional<std::size_t> literal_size(const std::string_view line) {
        if (line.size() < 3 || line.back() != '}') return std::nullopt;
        const auto open = line.rfind('{');
        if (open == std::string_view::npos) return std::nullopt;

        auto num = line.substr(open + 1, line.size() - open - 2);
        if (!num.empty() && num.back() == '+') num.remove_suffix(1);

        std::size_t size = 0;
        const auto [ptr, ec] = std::from_chars(num.data(), num.data() + num.size(), size);
        if (ec == std::errc() && ptr == num.data() + num.size()) return size;
        return std::nullopt;
    }

    line_builder::line_builder() {
        stack_.push_back({node::t_list, {}});
    }

    void line_builder::add_word(const std::string_view word) {
        node n;
        if (iequals(word, "NIL")) {
            n.type = node::t_nil;
        } else if (const auto value = to_u64(word)) {
            n.type = node::t_number;
            n.number = *value;
            n.text = word;
        } else {
            n.type = node::t_atom;
            n.text = word;
        }
        add(std::move(n));
    }

    void line_builder::open(const node::node_t type) {
        if (stack_.size() > 32) {       // 32 nested groups besides the line itself
            overflow_ = true;
            return;
        }
        stack_.push_back({type, {}});
    }

    void line_builder::pop_group() {
        node group;
        group.type = stack_.back().type;
        group.children = std::move(stack_.back().items);
        stack_.pop_back();
        add(std::move(group));
    }

    // Closes the nearest open group of the given type together with the unclosed groups inside it.
    // A closing bracket without an opening one is ignored.
    void line_builder::close(const node::node_t type) {
        std::size_t k = stack_.size();
        while (k > 1 && stack_[k - 1].type != type) --k;
        if (k <= 1) return;
        while (stack_.size() >= k) pop_group();
    }

    void line_builder::feed(const std::string_view fragment) {
        if (overflow_) return;
        constexpr auto none = std::string_view::npos;
        std::size_t word_start = none;

        const auto flush = [&](const std::size_t end) {
            if (word_start == none) return;
            add_word(fragment.substr(word_start, end - word_start));
            word_start = none;
        };

        for (std::size_t i = 0; i < fragment.size(); ++i) {
            switch (fragment[i]) {
                case ' ':
                case '\t': flush(i); break;
                case '(': flush(i); open(node::t_list); if (overflow_) return; break;
                case '[': flush(i); open(node::t_code); if (overflow_) return; break;
                case '<': flush(i); open(node::t_offset); if (overflow_) return; break;
                case ')': flush(i); close(node::t_list); break;
                case ']': flush(i); close(node::t_code); break;
                case '>': flush(i); close(node::t_offset); break;
                case '"': {
                    flush(i);
                    node str;
                    str.type = node::t_string;
                    for (++i; i < fragment.size() && fragment[i] != '"'; ++i) {
                        if (fragment[i] == '\\' && i + 1 < fragment.size()) ++i;
                        str.text.push_back(fragment[i]);
                    }
                    add(std::move(str));
                } break;
                default:
                    if (word_start == none) word_start = i;
                    break;
            }
        }
        flush(fragment.size());
    }

    void line_builder::literal(std::string data) {
        node n;
        n.type = node::t_string;
        n.text = std::move(data);
        add(std::move(n));
    }

    std::shared_ptr<line_t> line_builder::finish() {
        while (stack_.size() > 1) pop_group();
        auto line = std::make_shared<line_t>(std::move(stack_.front().items));
        stack_.front().items.clear();
        overflow_ = false;
        return line;
    }

    std::shared_ptr<line_t> parse_line(const std::string_view line) {
        line_builder builder;
        builder.feed(line);
        return builder.finish();
    }

    std::string user_message(const std::vector<node>& nodes) {
        std::string message;
        for (std::size_t i = 1; i < nodes.size(); ++i)
            if (nodes[i].is_text()) {
                if (!message.empty()) message.push_back(' ');
                message += nodes[i].text;
            }
        return message;
    }

    bool is_line_valid(const std::shared_ptr<line_t>& line,
        const std::vector<std::variant<node::node_t, std::unordered_set<node::node_t>>>& types) {
        if (line->size() < types.size()) return false;

        for (std::size_t i = 0; i < types.size(); i++) {
            if (std::holds_alternative<node::node_t>(types[i])) {
                if ((*line)[i].type != std::get<node::node_t>(types[i]))
                    return false;
            } else if (!std::get<std::unordered_set<node::node_t>>(types[i]).contains((*line)[i].type))
                return false;
        }
        return true;
    }

    std::string concat(const std::vector<std::string>& args) {
        std::string result;
        for (auto& line : args)
            if (!line.empty())
                result.append(line).append(" ");
        if (!result.empty())
            result.pop_back();
        return result;
    }

    std::optional<std::string> quote(const std::string_view text) {
        if (text.find('\0') != std::string_view::npos) return std::nullopt;
        // A quoted string of IMAP4rev1 has only 7-bit characters without CR and LF: other texts go as literals
        if (std::ranges::any_of(text, [](const unsigned char c) { return c == '\r' || c == '\n' || c >= 0x80; }))
            return make_literal(text);

        std::string out;
        out.reserve(text.size() + 2);
        out.push_back('"');
        for (const char c : text) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        out.push_back('"');
        return out;
    }

    namespace {
        constexpr std::string_view utf7_alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+,";

        // The code points of UTF-8 text; nullopt if it is not valid
        std::optional<std::vector<char32_t>> code_points(const std::string_view text) {
            std::vector<char32_t> out;
            for (std::size_t i = 0; i < text.size();) {
                const auto c = static_cast<unsigned char>(text[i]);
                const std::size_t length = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
                if (length == 0 || i + length > text.size()) return std::nullopt;
                char32_t code = length == 1 ? c : c & (0x7F >> length);
                for (std::size_t k = 1; k < length; ++k) {
                    const auto next = static_cast<unsigned char>(text[i + k]);
                    if ((next & 0xC0) != 0x80) return std::nullopt;
                    code = (code << 6) | (next & 0x3F);
                }
                if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return std::nullopt;
                out.push_back(code);
                i += length;
            }
            return out;
        }

        void append_utf8(std::string& out, const char32_t code) {
            if (code < 0x80) out.push_back(static_cast<char>(code));
            else if (code < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            } else if (code < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (code >> 18)));
                out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
        }
    }

    std::string encode_mailbox(const std::string_view utf8) {
        const auto codes = code_points(utf8);
        if (!codes) return std::string(utf8);
        std::string out;
        std::vector<std::uint16_t> run;         // UTF-16 of the characters that are not printable ASCII
        const auto flush = [&] {
            if (run.empty()) return;
            out.push_back('&');
            uint32_t bits = 0;
            int count = 0;
            for (const auto unit : run) {
                bits = (bits << 16) | unit;
                count += 16;
                while (count >= 6) {
                    count -= 6;
                    out.push_back(utf7_alphabet[(bits >> count) & 0x3F]);
                }
            }
            if (count > 0) out.push_back(utf7_alphabet[(bits << (6 - count)) & 0x3F]);
            out.push_back('-');
            run.clear();
        };
        for (const auto code : *codes) {
            if (code >= 0x20 && code <= 0x7E) {
                flush();
                out.push_back(static_cast<char>(code));
                if (code == '&') out.push_back('-');
            } else if (code >= 0x10000) {
                run.push_back(static_cast<std::uint16_t>(0xD800 + ((code - 0x10000) >> 10)));
                run.push_back(static_cast<std::uint16_t>(0xDC00 + ((code - 0x10000) & 0x3FF)));
            } else
                run.push_back(static_cast<std::uint16_t>(code));
        }
        flush();
        return out;
    }

    std::string decode_mailbox(const std::string_view utf7) {
        std::string out;
        for (std::size_t i = 0; i < utf7.size(); ++i) {
            if (utf7[i] != '&') {
                out.push_back(utf7[i]);
                continue;
            }
            const auto end = utf7.find('-', i + 1);
            if (end == std::string_view::npos) return std::string(utf7);
            if (end == i + 1) {
                out.push_back('&');         // "&-"
                i = end;
                continue;
            }
            uint32_t bits = 0;
            int count = 0;
            std::vector<std::uint16_t> units;
            for (std::size_t k = i + 1; k < end; ++k) {
                const auto pos = utf7_alphabet.find(utf7[k]);
                if (pos == std::string_view::npos) return std::string(utf7);
                bits = (bits << 6) | static_cast<uint32_t>(pos);
                count += 6;
                if (count >= 16) {
                    count -= 16;
                    units.push_back(static_cast<std::uint16_t>((bits >> count) & 0xFFFF));
                }
            }
            for (std::size_t k = 0; k < units.size(); ++k) {
                char32_t code = units[k];
                if (code >= 0xD800 && code <= 0xDBFF && k + 1 < units.size() && units[k + 1] >= 0xDC00 && units[k + 1] <= 0xDFFF)
                    code = 0x10000 + ((code - 0xD800) << 10) + (units[++k] - 0xDC00);
                else if (code >= 0xD800 && code <= 0xDFFF)
                    return std::string(utf7);
                append_utf8(out, code);
            }
            i = end;
        }
        return out;
    }

    std::string make_literal(const std::string_view data) {
        std::string out(1, literal_mark);
        out.append(std::to_string(data.size())).push_back(literal_mark);
        out.append(data);
        return out;
    }

    bool has_8bit(const std::string_view text) {
        return std::ranges::any_of(text, [](const unsigned char c) { return c >= 0x80; });
    }

    std::vector<chunk> split_literals(const std::string_view message, const literal_mode mode) {
        constexpr std::size_t literal_minus_limit = 4096;
        std::vector<chunk> result;
        std::string current;
        std::size_t pos = 0;
        while (true) {
            const auto mark = message.find(literal_mark, pos);
            if (mark == std::string_view::npos) {
                current.append(message.substr(pos));
                break;
            }
            current.append(message.substr(pos, mark - pos));

            const auto size_end = message.find(literal_mark, mark + 1);
            std::size_t size = 0;
            const auto size_text = message.substr(mark + 1, size_end == std::string_view::npos ? 0 : size_end - mark - 1);
            const auto [ptr, ec] = std::from_chars(size_text.data(), size_text.data() + size_text.size(), size);
            if (size_end == std::string_view::npos || ec != std::errc{} || ptr != size_text.data() + size_text.size()
                || size_end + 1 + size > message.size())
                throw std::invalid_argument("Invalid literal in the command.");

            const bool non_sync = mode == literal_mode::plus || (mode == literal_mode::minus && size <= literal_minus_limit);
            current.append("{").append(std::to_string(size)).append(non_sync ? "+}" : "}");
            result.push_back({std::move(current), !non_sync});
            current.clear();

            current.append(message.substr(size_end + 1, size));
            pos = size_end + 1 + size;
        }
        result.push_back({std::move(current), false});
        return result;
    }

    bool is_atom(const std::string_view text) {
        if (text.empty()) return false;
        return std::ranges::none_of(text, [](const unsigned char c) {
            return c <= ' ' || c == 127 || c == '(' || c == ')' || c == '{' || c == '%' || c == '*' || c == '"' || c == '\\' || c == ']';
        });
    }

    // ======================================================================
    // Rules table
    // ======================================================================
    std::size_t rule::required() const {
        std::size_t count = 0;
        for (const auto& a : args) if (!a.optional) ++count;
        return count;
    }

    const rule_map rules = [] {
        using enum response_type;
        using enum arg_t;
        return rule_map {
            // Status responses (* <STATUS> [resp_text_code] text)
            {"OK",       {ok,       {opt(resp_text_code), text}}},
            {"NO",       {no,       {opt(resp_text_code), text}}},
            {"BAD",      {bad,      {opt(resp_text_code), text}}},
            {"PREAUTH",  {preauth,  {opt(resp_text_code), text}}},
            {"BYE",      {bye,      {opt(resp_text_code), text}}},

            // Responses starting with a keyword (* <KEYWORD> ...)
            {"CAPABILITY", {capability, {words}}},
            {"ENABLED",    {enabled,    {words}}},
            {"LIST",       {list,       {string_list, string, mailbox, opt(list_extended)}}},
            {"STATUS",     {status,     {mailbox, status_att_list}}},
            {"FLAGS",      {flags,      {string_list}}},
            // RFC 3501 only (obsolete in RFC 9051): LSUB and SEARCH responses
            {"LSUB",       {lsub,       {string_list, string, mailbox}}},
            {"SEARCH",     {search,     {number_list, opt(number)}}},
            {"ESEARCH",    {esearch,    {opt(search_correlator), opt(word("UID")), opt(search_return_data_list)}}},

            // Numeric responses (* <number> <KEYWORD> ...)
            {"EXISTS",     {exists,     {number}}},
            {"RECENT",     {recent,     {number}}}, // RFC 3501 only
            {"EXPUNGE",    {expunge,    {nz_number}}},
            {"FETCH",      {fetch,      {nz_number, msg_att_list}}},

            // IETF extensions (* <EXT_KEYWORD> ...)
            {"NAMESPACE", {namespace_, {namespace_list, namespace_list, namespace_list}}},
            {"VANISHED",   {vanished,   {opt(word("EARLIER")), uid_set}}},
            {"QUOTA",      {quota,      {string, quota_resource_list}}},
            {"QUOTAROOT",  {quotaroot,  {mailbox, words}}},           // RFC 9208: mailbox *(SP astring), no parentheses
            {"ACL",        {acl,        {mailbox, pair_list}}},
            {"LISTRIGHTS", {listrights, {mailbox, string, words}}},
            {"MYRIGHTS",   {myrights,   {mailbox, string}}},
            {"METADATA",   {metadata,   {mailbox, pair_list}}},
            {"ANNOTATE",   {annotate,   {mailbox, annotate_data_list}}},
            {"CONVERSION", {conversion, {string, string, opt(string_list)}}},
            {"ID",         {id,         {pair_list}}},
            {"SORT",       {sort,       {number_list}}},
            {"THREAD",     {thread,     {thread_tree_list}}},
            {"LANGUAGE",   {language,   {string_list}}},
            {"COMPARATOR", {comparator, {string, opt(string_list)}}},
            {"GENURLAUTH", {genurlauth, {string}}},
            {"CONVERTED",  {converted,  {nz_number, search_correlator, convert_att_list}}},
            {"FILTER",     {filter,     {string, string}}},
            {"UIDBATCHES", {uidbatches, {opt(search_correlator), uid_set}}}
        };
    }();

    bool numbered(const response_type type) {
        using enum response_type;
        return type == exists || type == recent || type == expunge || type == fetch || type == converted;
    }

    const rule* find(const line_t& line) {
        if (line.empty()) return nullptr;

        std::size_t key = 0;
        if (line.front().type == node::t_number) {
            if (line.size() < 2) return nullptr;
            key = 1;
        }
        if (line[key].type != node::t_atom) return nullptr;

        const auto it = rules.find(line[key].text);
        if (it == rules.end()) return nullptr;
        // a keyword in the second node is allowed only for numeric responses
        if ((key == 1) != numbered(it->second.type)) return nullptr;
        return &it->second;
    }

    // ======================================================================
    // parsed
    // ======================================================================
    namespace {
        template <typename T, std::size_t I = 0>
        constexpr std::size_t index_of() {
            if constexpr (std::is_same_v<std::variant_alternative_t<I, value_t>, T>) return I;
            else return index_of<T, I + 1>();
        }

        // Index of the value_t alternative that holds the given argument type
        std::size_t value_index(const arg_t type) {
            using enum arg_t;
            switch (type) {
                case text: case string: case mailbox: return index_of<std::string>();
                case words: case string_list: return index_of<std::vector<std::string>>();
                case number: case nz_number: return index_of<uint64_t>();
                case number_list: return index_of<std::vector<uint64_t>>();
                case uid_set: return index_of<std::vector<uid_range>>();
                case pair_list: return index_of<std::vector<name_value>>();
                case keyword: return index_of<bool>();
                case resp_text_code: return index_of<text_code>();
                case list_extended: return index_of<list_extension>();
                case status_att_list: return index_of<std::vector<status_att>>();
                case msg_att_list: return index_of<std::shared_ptr<msg_att>>();
                case search_correlator: return index_of<correlator>();
                case search_return_data_list: return index_of<std::vector<search_return_item>>();
                case namespace_list: return index_of<std::vector<namespace_entry>>();
                case quota_resource_list: return index_of<std::vector<quota_resource>>();
                case annotate_data_list: return index_of<std::vector<annotate_data>>();
                case thread_tree_list: return index_of<std::vector<thread_node>>();
                case convert_att_list: return index_of<convert_data>();
            }
            return index_of<std::monostate>();
        }
    }

    bool parsed::valid() const {
        if (!definition || args.size() != definition->args.size()) return false;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto& declared = definition->args[i];
            if (std::holds_alternative<std::monostate>(args[i])) {
                // NIL is a legal value for string arguments
                if (!declared.optional && declared.type != arg_t::string && declared.type != arg_t::mailbox) return false;
            } else if (args[i].index() != value_index(declared.type))
                return false;
        }
        return true;
    }

    std::optional<std::size_t> parsed::slot(const arg_t arg_type, const std::size_t nth) const {
        if (!definition) return std::nullopt;
        std::size_t found = 0;
        for (std::size_t i = 0; i < definition->args.size(); ++i)
            if (definition->args[i].type == arg_type && found++ == nth)
                return i;
        return std::nullopt;
    }

    bool parsed::has(const std::size_t n) const {
        return n < args.size() && !std::holds_alternative<std::monostate>(args[n]);
    }

    bool parsed::has(const arg_t arg_type, const std::size_t nth) const {
        const auto n = slot(arg_type, nth);
        return n && has(*n);
    }

    // ======================================================================
    // Parser
    // ======================================================================
    namespace {
        using nodes_t = std::vector<node>;
        using result_t = std::optional<value_t>; // empty result means a parsing failure

        // Text of an atom, string or number; nullptr for NIL and groups. No copies are made.
        const std::string* scalar(const node& n) {
            return n.is_text() ? &n.text : nullptr;
        }

        bool is_keyword(const node& n, const std::string_view word) {
            return n.type == node::t_atom && iequals(n.text, word);
        }

        // Any node as text: lists in parentheses, codes in brackets, offsets in angle brackets
        std::string stringify(const node& n) {
            if (n.is_text()) return n.text;
            if (n.type == node::t_nil) return "NIL";
            const char* open = n.type == node::t_list ? "(" : n.type == node::t_code ? "[" : "<";
            const char* close = n.type == node::t_list ? ")" : n.type == node::t_code ? "]" : ">";
            std::string out = open;
            bool first = true;
            for (const auto& child : n.children) {
                if (!first) out.push_back(' ');
                out += stringify(child);
                first = false;
            }
            return out + close;
        }

        void flatten(const node& n, std::vector<std::string>& out) {
            if (n.is_text()) out.push_back(n.text);
            else if (n.is_group())
                for (const auto& child : n.children) flatten(child, out);
        }

        // NIL gives an empty optional, a scalar gives its text; anything else is a failure
        bool read_nstring(const node& n, std::optional<std::string>& out) {
            if (n.type == node::t_nil) { out.reset(); return true; }
            if (const auto* s = scalar(n)) { out = *s; return true; }
            return false;
        }

        // "5", "1:7", "1:3,5,9:12"
        std::optional<std::vector<uid_range>> parse_set(const std::string& s) {
            std::vector<uid_range> ranges;
            std::size_t start = 0;
            while (true) {
                const auto comma = s.find(',', start);
                const std::string_view part = std::string_view(s).substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (const auto colon = part.find(':'); colon == std::string_view::npos) {
                    const auto v = to_u64(part);
                    if (!v) return std::nullopt;
                    ranges.push_back({*v, *v});
                } else {
                    const auto first = to_u64(part.substr(0, colon));
                    const auto last = to_u64(part.substr(colon + 1));
                    if (!first || !last) return std::nullopt;
                    ranges.push_back({*first, *last});
                }
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            return ranges;
        }

        // name value name value ... starting at index from
        std::optional<std::vector<name_value>> parse_pairs(const nodes_t& items, const std::size_t from) {
            if (from > items.size() || (items.size() - from) % 2 != 0) return std::nullopt;
            std::vector<name_value> pairs;
            pairs.reserve((items.size() - from) / 2);
            for (std::size_t i = from; i < items.size(); i += 2) {
                const auto* name = scalar(items[i]);
                if (!name) return std::nullopt;
                name_value pair{*name, std::nullopt};
                if (!read_nstring(items[i + 1], pair.value)) return std::nullopt;
                pairs.push_back(std::move(pair));
            }
            return pairs;
        }

        std::optional<std::vector<address>> parse_addresses(const node& n) {
            std::vector<address> addresses;
            if (n.type == node::t_nil) return addresses;
            if (n.type != node::t_list) return std::nullopt;
            for (const auto& item : n.children) {
                if (item.type != node::t_list || item.children.size() < 4) return std::nullopt;
                const auto& f = item.children;
                address addr;
                if (!read_nstring(f[0], addr.name) || !read_nstring(f[1], addr.route)
                    || !read_nstring(f[2], addr.mailbox) || !read_nstring(f[3], addr.host)) return std::nullopt;
                addresses.push_back(std::move(addr));
            }
            return addresses;
        }

        std::optional<envelope> parse_envelope(const nodes_t& f) {
            if (f.size() < 10) return std::nullopt;
            envelope env;
            if (!read_nstring(f[0], env.date) || !read_nstring(f[1], env.subject)
                || !read_nstring(f[8], env.in_reply_to) || !read_nstring(f[9], env.message_id)) return std::nullopt;

            std::vector<address>* const targets[] = {&env.from, &env.sender, &env.reply_to, &env.to, &env.cc, &env.bcc};
            for (std::size_t i = 0; i < 6; ++i) {
                auto addresses = parse_addresses(f[i + 2]);
                if (!addresses) return std::nullopt;
                *targets[i] = std::move(*addresses);
            }
            return env;
        }

        // ("ATTACHMENT" ("FILENAME" "a.pdf")) or NIL; a broken one is ignored, the extension data is optional
        void parse_disposition(const nodes_t& items, const std::size_t index, body_part& part) {
            if (index >= items.size() || items[index].type != node::t_list || items[index].children.empty()) return;
            const auto& fields = items[index].children;
            const auto* type = scalar(fields[0]);
            if (!type) return;
            part.disposition = *type;
            if (fields.size() > 1 && fields[1].type == node::t_list)
                if (auto params = parse_pairs(fields[1].children, 0))
                    for (auto& p : *params) part.disposition_parameters.push_back({std::move(p.name), p.value.value_or("")});
        }

        std::optional<body_part> parse_body(const nodes_t& items) {
            body_part part;
            if (items.empty()) return std::nullopt;

            if (items[0].type == node::t_list) { // multipart: (part)(part) subtype ...
                std::size_t i = 0;
                for (; i < items.size() && items[i].type == node::t_list; ++i) {
                    auto child = parse_body(items[i].children);
                    if (!child) return std::nullopt;
                    part.parts.push_back(std::move(*child));
                }
                const auto* subtype = i < items.size() ? scalar(items[i]) : nullptr;
                if (!subtype) return std::nullopt;
                part.subtype = *subtype;
                parse_disposition(items, i + 2, part);      // subtype, parameters, disposition
                return part;
            }

            if (items.size() < 7) return std::nullopt;
            const auto* type = scalar(items[0]);
            const auto* subtype = scalar(items[1]);
            if (!type || !subtype) return std::nullopt;
            part.type = *type;
            part.subtype = *subtype;

            if (items[2].type == node::t_list) {
                auto params = parse_pairs(items[2].children, 0);
                if (!params) return std::nullopt;
                for (auto& p : *params) part.parameters.push_back({std::move(p.name), p.value.value_or("")});
            } else if (items[2].type != node::t_nil) return std::nullopt;

            if (!read_nstring(items[3], part.id) || !read_nstring(items[4], part.description)
                || !read_nstring(items[5], part.encoding)) return std::nullopt;
            if (items[6].type != node::t_number) return std::nullopt;
            part.size = items[6].number;
            // The extension data after the basic fields: MD5, disposition ... (RFC 9051, 7.5.2)
            std::size_t md5 = 7;
            if (iequals(*type, "TEXT") && items.size() > 7 && items[7].type == node::t_number) {
                part.lines = items[7].number;
                md5 = 8;
            } else if (iequals(*type, "MESSAGE") && (iequals(*subtype, "RFC822") || iequals(*subtype, "GLOBAL")))
                md5 = 10;                                   // envelope, body, lines
            parse_disposition(items, md5 + 1, part);
            return part;
        }

        // <origin> of a partial fetch: "<0>" or "<0.1024>"
        std::optional<uint64_t> parse_origin(const node& offset) {
            if (offset.children.empty() || !offset.children.front().is_text()) return std::nullopt;
            const std::string_view text = offset.children.front().text;
            return to_u64(text.substr(0, text.find('.')));
        }

        std::optional<convert_data> parse_convert_att(const nodes_t& items) {
            convert_data out;
            std::size_t i = 0;
            while (i < items.size()) {
                const auto* name = scalar(items[i++]);
                if (!name) return std::nullopt;
                if (iequals(*name, "UID")) {
                    if (i >= items.size() || items[i].type != node::t_number) return std::nullopt;
                    out.uid = items[i++].number;
                    continue;
                }
                if (iequals(*name, "ERROR")) {
                    if (i < items.size()) {
                        convert_value value;
                        value.item = "ERROR";
                        if (const auto* text = scalar(items[i])) value.error = *text;
                        ++i;
                        while (i < items.size()) ++i;
                        out.values.push_back(std::move(value));
                    }
                    continue;
                }
                convert_value value;
                value.item = *name;
                if (i < items.size() && items[i].type == node::t_code) {
                    std::string section;
                    for (const auto& child : items[i].children) {
                        if (!section.empty()) section.push_back(' ');
                        section += stringify(child);
                    }
                    ++i;
                    value.item += "[" + section + "]";
                }
                if (i < items.size() && items[i].type == node::t_offset) ++i;
                if (iequals(*name, "BINARY.SIZE")) {
                    if (i < items.size() && items[i].type == node::t_number) value.size = items[i++].number;
                    else if (i < items.size() && items[i].type == node::t_list) {
                        value.error = stringify(items[i++]);
                    } else return std::nullopt;
                } else if (iequals(*name, "AVAILABLECONVERSIONS")) {
                    if (i >= items.size() || items[i].type != node::t_list) return std::nullopt;
                    flatten(items[i++], value.types);
                } else if (iequals(*name, "BODYPARTSTRUCTURE")) {
                    if (i >= items.size()) return std::nullopt;
                    ++i;
                } else { // BINARY / BODY
                    if (i >= items.size()) return std::nullopt;
                    if (items[i].type == node::t_list) value.error = stringify(items[i++]);
                    else if (!read_nstring(items[i++], value.data)) return std::nullopt;
                }
                out.values.push_back(std::move(value));
            }
            return out;
        }

        std::shared_ptr<msg_att> parse_msg_att(const nodes_t& items) {
            auto att = std::make_shared<msg_att>();
            std::size_t i = 0;
            while (i < items.size()) {
                const auto* name = scalar(items[i++]);
                if (!name) return nullptr;

                // BODY[section]<origin> data. The name may be written as one atom (BODY[HEADER], BODY.PEEK[],
                // RFC822.TEXT) or as an atom followed by a code (BODY [HEADER]); the section is the same.
                const bool binary_size = iequals(*name, "BINARY.SIZE");
                const bool binary = iequals(*name, "BINARY") || iequals(*name, "BINARY.PEEK");
                const bool body_name = iequals(*name, "BODY") || iequals(*name, "BODY.PEEK") || iequals(*name, "RFC822")
                    || iequals(*name, "RFC822.TEXT") || iequals(*name, "RFC822.HEADER") || binary || binary_size;
                if (body_name && i < items.size() && items[i].type == node::t_code) {
                    body_section section;
                    for (const auto& child : items[i++].children) {
                        if (!section.section.empty()) section.section.push_back(' ');
                        section.section += stringify(child);
                    }
                    if (i < items.size() && items[i].type == node::t_offset)
                        section.origin = parse_origin(items[i++]);
                    section.binary = binary;
                    section.size_only = binary_size;
                    if (binary_size) {
                        if (i < items.size() && items[i].type == node::t_number) section.size = items[i++].number;
                        else return nullptr;
                    } else if (i < items.size() && !read_nstring(items[i++], section.data)) return nullptr;
                    att->sections.push_back(std::move(section));
                    continue;
                }
                if (iequals(*name, "RFC822") || iequals(*name, "RFC822.TEXT")) { // the whole message without a section
                    body_section section;
                    if (i < items.size() && !read_nstring(items[i++], section.data)) return nullptr;
                    att->sections.push_back(std::move(section));
                    continue;
                }

                if (i >= items.size()) return nullptr;
                const node& v = items[i++];
                if (iequals(*name, "FLAGS")) {
                    if (v.type != node::t_list) return nullptr;
                    std::vector<std::string> flags;
                    flags.reserve(v.children.size());
                    for (const auto& f : v.children) {
                        const auto* s = scalar(f);
                        if (!s) return nullptr;
                        flags.push_back(*s);
                    }
                    att->flags = std::move(flags);
                } else if (iequals(*name, "UID")) {
                    if (v.type != node::t_number) return nullptr;
                    att->uid = v.number;
                } else if (iequals(*name, "RFC822.SIZE")) {
                    if (v.type != node::t_number) return nullptr;
                    att->size = v.number;
                } else if (iequals(*name, "MODSEQ")) {
                    const node& n = v.type == node::t_list && !v.children.empty() ? v.children.front() : v;
                    if (n.type != node::t_number) return nullptr;
                    att->modseq = n.number;
                } else if (iequals(*name, "INTERNALDATE")) {
                    const auto* s = scalar(v);
                    if (!s) return nullptr;
                    att->internal_date = *s;
                } else if (iequals(*name, "SAVEDATE")) {
                    if (!read_nstring(v, att->savedate)) return nullptr;
                } else if (iequals(*name, "EMAILID")) {
                    if (!read_nstring(v, att->emailid)) return nullptr;
                } else if (iequals(*name, "THREADID")) {
                    if (!read_nstring(v, att->threadid)) return nullptr;
                } else if (iequals(*name, "PREVIEW")) {
                    if (!read_nstring(v, att->preview)) return nullptr;
                } else if (iequals(*name, "SNIPPET")) {
                    if (!read_nstring(v, att->snippet)) return nullptr;
                } else if (iequals(*name, "ENVELOPE")) {
                    if (v.type != node::t_list) return nullptr;
                    auto env = parse_envelope(v.children);
                    if (!env) return nullptr;
                    att->env = std::move(*env);
                } else if (iequals(*name, "BODYSTRUCTURE") || iequals(*name, "BODY")) {
                    if (v.type != node::t_list) return nullptr;
                    auto body = parse_body(v.children);
                    if (!body) return nullptr;
                    att->body_structure = std::move(*body);
                } else if (iequals(*name, "ANNOTATION")) {
                    if (v.type != node::t_list) return nullptr;
                    std::size_t k = 0;
                    while (k < v.children.size()) {
                        const auto* entry = scalar(v.children[k++]);
                        if (!entry || k >= v.children.size() || v.children[k].type != node::t_list) return nullptr;
                        auto pairs = parse_pairs(v.children[k++].children, 0);
                        if (!pairs) return nullptr;
                        annotate_data data{*entry, {}};
                        for (auto& pair : *pairs) data.attributes.push_back({std::move(pair.name), std::move(pair.value)});
                        att->annotations.push_back(std::move(data));
                    }
                } // unknown data items are skipped together with their value
            }
            return att;
        }

        // RFC 5256 thread: (3 6 (4 23)(44 7 96)) - numbers form a chain, trailing lists are branches
        thread_node parse_thread(const nodes_t& items, const std::size_t idx) {
            thread_node tn;
            std::size_t branches = idx;
            if (idx < items.size() && items[idx].type == node::t_number) {
                tn.number = items[idx].number;
                if (idx + 1 < items.size() && items[idx + 1].type == node::t_number) {
                    tn.children.push_back(parse_thread(items, idx + 1));
                    return tn;
                }
                branches = idx + 1;
            }
            for (std::size_t i = branches; i < items.size(); ++i)
                if (items[i].type == node::t_list) tn.children.push_back(parse_thread(items[i].children, 0));
            return tn;
        }

        struct cursor {
            const nodes_t& nodes;
            std::size_t pos {0};

            [[nodiscard]] bool done() const { return pos >= nodes.size(); }
            [[nodiscard]] const node& cur() const { return nodes[pos]; }
        };

        result_t parse_arg(const arg& a, cursor& c) {
            using enum arg_t;

            // Optional arguments that are not found yield an empty value, required ones fail the parsing
            const auto absent = [&a]() -> result_t {
                if (a.optional) return value_t{};
                return std::nullopt;
            };

            switch (a.type) {
                case text: {
                    std::string out;
                    for (; !c.done(); ++c.pos) {
                        if (!out.empty()) out.push_back(' ');
                        out += stringify(c.cur());
                    }
                    return value_t{std::move(out)};
                }
                case words: {
                    std::vector<std::string> out;
                    for (; !c.done(); ++c.pos) flatten(c.cur(), out);
                    return value_t{std::move(out)};
                }
                case number:
                case nz_number: {
                    if (c.done() || c.cur().type != node::t_number) return absent();
                    const uint64_t v = c.cur().number;
                    if (a.type == nz_number && v == 0) return std::nullopt;
                    ++c.pos;
                    return value_t{v};
                }
                case number_list: {
                    std::vector<uint64_t> out;
                    for (; !c.done() && c.cur().type == node::t_number; ++c.pos) out.push_back(c.cur().number);
                    return value_t{std::move(out)};
                }
                case string:
                case mailbox: {
                    if (c.done()) return absent();
                    if (c.cur().type == node::t_nil) { ++c.pos; return value_t{}; }
                    const auto* s = scalar(c.cur());
                    if (!s) return absent();
                    ++c.pos;
                    return value_t{*s};
                }
                case string_list: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    std::vector<std::string> out;
                    out.reserve(c.cur().children.size());
                    for (const auto& item : c.cur().children) {
                        const auto* s = scalar(item);
                        if (!s) return std::nullopt;
                        out.push_back(*s);
                    }
                    ++c.pos;
                    return value_t{std::move(out)};
                }
                case uid_set: {
                    const auto* s = c.done() ? nullptr : scalar(c.cur());
                    if (!s) return absent();
                    auto ranges = parse_set(*s);
                    if (!ranges) return absent();
                    ++c.pos;
                    return value_t{std::move(*ranges)};
                }
                case pair_list: {
                    std::optional<std::vector<name_value>> pairs;
                    if (!c.done() && c.cur().type == node::t_list) {
                        pairs = parse_pairs(c.cur().children, 0);
                        ++c.pos;
                    } else if (!c.done() && c.cur().type == node::t_nil) {
                        pairs.emplace();
                        ++c.pos;
                    } else {
                        pairs = parse_pairs(c.nodes, c.pos);
                        c.pos = c.nodes.size();
                    }
                    if (!pairs) return std::nullopt;
                    return value_t{std::move(*pairs)};
                }
                case keyword: {
                    if (!c.done()) {
                        const node& n = c.cur();
                        if (is_keyword(n, a.keyword_text)
                            || (n.type == node::t_list && n.children.size() == 1 && is_keyword(n.children.front(), a.keyword_text))) {
                            ++c.pos;
                            return value_t{true};
                        }
                    }
                    if (a.optional) return value_t{false};
                    return std::nullopt;
                }
                case resp_text_code: {
                    if (c.done() || c.cur().type != node::t_code) return absent();
                    const auto& items = c.cur().children;
                    ++c.pos;
                    if (items.empty() || items[0].type != node::t_atom) return value_t{}; // not a code
                    text_code code{upper(items[0].text), {}};
                    for (std::size_t i = 1; i < items.size(); ++i) flatten(items[i], code.args);
                    return value_t{std::move(code)};
                }
                case list_extended: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    const auto& items = c.cur().children;
                    ++c.pos;
                    list_extension ext;
                    for (std::size_t i = 0; i + 1 < items.size(); i += 2) {
                        const auto* key = scalar(items[i]);
                        if (!key) continue;
                        std::vector<std::string> values;
                        flatten(items[i + 1], values);
                        if (iequals(*key, "OLDNAME") && !values.empty()) ext.old_name = std::move(values.front());
                        else if (iequals(*key, "CHILDINFO")) ext.child_info = std::move(values);
                    }
                    return value_t{std::move(ext)};
                }
                case status_att_list: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    const auto& items = c.cur().children;
                    if (items.size() % 2 != 0) return std::nullopt;
                    std::vector<status_att> out;
                    out.reserve(items.size() / 2);
                    for (std::size_t i = 0; i < items.size(); i += 2) {
                        const auto* name = scalar(items[i]);
                        if (!name) return std::nullopt;
                        status_att att{*name, uint64_t{0}};
                        if (items[i + 1].type == node::t_number) att.value = items[i + 1].number;
                        else {
                            std::vector<std::string> values;
                            flatten(items[i + 1], values);
                            att.value = values.empty() ? std::string() : std::move(values.front());
                        }
                        out.push_back(std::move(att));
                    }
                    ++c.pos;
                    return value_t{std::move(out)};
                }
                case msg_att_list: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    auto att = parse_msg_att(c.cur().children);
                    if (!att) return std::nullopt;
                    ++c.pos;
                    return value_t{std::move(att)};
                }
                case search_correlator: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    const auto& items = c.cur().children;
                    ++c.pos;
                    correlator out;
                    for (std::size_t i = 0; i + 1 < items.size(); i += 2) {
                        const auto* key = scalar(items[i]);
                        const auto* v = scalar(items[i + 1]);
                        if (!key || !v) continue;
                        if (iequals(*key, "TAG")) out.tag = *v;
                        else if (iequals(*key, "MAILBOX")) out.mailbox = *v;
                        else if (iequals(*key, "UIDVALIDITY")) out.uid_validity = to_u64(*v);
                    }
                    return value_t{std::move(out)};
                }
                case search_return_data_list: {
                    if ((c.nodes.size() - std::min(c.pos, c.nodes.size())) % 2 != 0) return std::nullopt;
                    std::vector<search_return_item> out;
                    for (; !c.done(); c.pos += 2) {
                        const auto* name = scalar(c.cur());
                        if (!name) return std::nullopt;
                        const node& v = c.nodes[c.pos + 1];
                        search_return_item item{*name, uint64_t{0}};
                        if (v.type == node::t_number) item.value = v.number;
                        else item.value = stringify(v);
                        out.push_back(std::move(item));
                    }
                    return value_t{std::move(out)};
                }
                case convert_att_list: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    auto converted = parse_convert_att(c.cur().children);
                    if (!converted) return std::nullopt;
                    ++c.pos;
                    return value_t{std::move(*converted)};
                }
                case namespace_list: {
                    if (c.done()) return absent();
                    std::vector<namespace_entry> out;
                    if (c.cur().type == node::t_nil) { ++c.pos; return value_t{std::move(out)}; }
                    if (c.cur().type != node::t_list) return absent();
                    for (const auto& descr : c.cur().children) {
                        if (descr.type != node::t_list || descr.children.empty()) return std::nullopt;
                        const auto& f = descr.children;
                        const auto* prefix = scalar(f[0]);
                        if (!prefix) return std::nullopt;
                        namespace_entry entry{*prefix, std::nullopt};
                        if (f.size() > 1 && !read_nstring(f[1], entry.delimiter)) return std::nullopt;
                        out.push_back(std::move(entry));
                    }
                    ++c.pos;
                    return value_t{std::move(out)};
                }
                case quota_resource_list: {
                    if (c.done() || c.cur().type != node::t_list) return absent();
                    const auto& items = c.cur().children;
                    if (items.size() % 3 != 0) return std::nullopt;
                    std::vector<quota_resource> out;
                    for (std::size_t i = 0; i < items.size(); i += 3) {
                        const auto* name = scalar(items[i]);
                        if (!name || items[i + 1].type != node::t_number || items[i + 2].type != node::t_number)
                            return std::nullopt;
                        out.push_back({*name, items[i + 1].number, items[i + 2].number});
                    }
                    ++c.pos;
                    return value_t{std::move(out)};
                }
                case annotate_data_list: {
                    std::vector<annotate_data> out;
                    while (!c.done()) {
                        const auto* entry = scalar(c.cur());
                        if (!entry || c.pos + 1 >= c.nodes.size() || c.nodes[c.pos + 1].type != node::t_list)
                            return std::nullopt;
                        auto pairs = parse_pairs(c.nodes[c.pos + 1].children, 0);
                        if (!pairs) return std::nullopt;
                        annotate_data data{*entry, {}};
                        for (auto& p : *pairs) data.attributes.push_back({std::move(p.name), std::move(p.value)});
                        out.push_back(std::move(data));
                        c.pos += 2;
                    }
                    return value_t{std::move(out)};
                }
                case thread_tree_list: {
                    std::vector<thread_node> out;
                    for (; !c.done(); ++c.pos) {
                        if (c.cur().type != node::t_list) return std::nullopt;
                        out.push_back(parse_thread(c.cur().children, 0));
                    }
                    return value_t{std::move(out)};
                }
            }
            return std::nullopt;
        }
    }

    std::optional<parsed> parse(const line_t& line) {
        const rule* const found = find(line);
        if (!found) return std::nullopt;

        parsed result{found->type, {}, found};
        result.args.reserve(found->args.size());

        cursor c{line};
        std::size_t first = 0;
        if (numbered(found->type)) {
            // "<number> KEYWORD ...": the first argument is the number, then the keyword is skipped
            auto v = parse_arg(found->args.front(), c);
            if (!v) return std::nullopt;
            result.args.push_back(std::move(*v));
            ++c.pos;
            first = 1;
        } else
            c.pos = 1; // skip the keyword

        for (std::size_t i = first; i < found->args.size(); ++i) {
            auto v = parse_arg(found->args[i], c);
            if (!v) return std::nullopt;
            result.args.push_back(std::move(*v));
        }
        return result;
    }

    std::optional<parsed> parse(const std::shared_ptr<line_t>& line) {
        return line ? parse(*line) : std::nullopt;
    }
}
