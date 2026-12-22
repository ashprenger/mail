// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// The tests of the lexer of the IMAP client (src/imap/lexis): the lines of the servers are read as the session reads
// them (line by line, the literals by their size) and are compared with the expected tree and the parsed result.
// The examples are from RFC 9051 and RFC 3501 and from the answers of real servers.
// Returns 0 if everything has passed.

#include <algorithm>
#include <iostream>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "lexis.h"
#include "access.h"
#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/object_message.h>

namespace lexis = ashprenger::mail::imap::lexis;

namespace {
    int failures = 0;
    int checks = 0;

    void check(const bool condition, const std::string& name, const std::string& detail = {}) {
        ++checks;
        if (!condition) {
            ++failures;
            std::cout << "FAIL  " << name << (detail.empty() ? "" : ": " + detail) << std::endl;
        }
    }

    // The bytes of the server, as the session reads them: a line that ends with {N} is continued after N bytes
    std::vector<std::shared_ptr<lexis::line_t>> read(const std::string_view raw) {
        std::vector<std::shared_ptr<lexis::line_t>> lines;
        lexis::line_builder builder;
        std::size_t pos = 0;
        while (pos < raw.size()) {
            const auto end = raw.find("\r\n", pos);
            if (end == std::string_view::npos) break;
            const auto line = raw.substr(pos, end - pos);
            pos = end + 2;
            if (const auto size = lexis::literal_size(line)) {
                builder.feed(line.substr(0, line.rfind('{')));
                builder.literal(std::string(raw.substr(pos, *size)));
                pos += *size;
            } else {
                builder.feed(line);
                lines.push_back(builder.finish());
            }
        }
        return lines;
    }

    std::string dump(const std::vector<lexis::node>& nodes);

    std::string dump(const lexis::node& n) {
        switch (n.type) {
            case lexis::node::t_atom: return n.text;
            case lexis::node::t_number: return "#" + n.text;
            case lexis::node::t_string: return "\"" + n.text + "\"";
            case lexis::node::t_nil: return "NIL";
            case lexis::node::t_list: return "(" + dump(n.children) + ")";
            case lexis::node::t_code: return "[" + dump(n.children) + "]";
            case lexis::node::t_offset: return "<" + dump(n.children) + ">";
        }
        return "?";
    }

    std::string dump(const std::vector<lexis::node>& nodes) {
        std::string result;
        for (const auto& n : nodes) {
            if (!result.empty()) result += ' ';
            result += dump(n);
        }
        return result;
    }

    // One line: its tree must be `expected`
    std::shared_ptr<lexis::line_t> tree(const std::string& name, const std::string& raw, const std::string& expected) {
        const auto lines = read(raw + "\r\n");
        if (lines.size() != 1) {
            check(false, name, std::to_string(lines.size()) + " lines");
            return std::make_shared<lexis::line_t>();
        }
        check(dump(*lines.front()) == expected, name, "\n      got      " + dump(*lines.front()) + "\n      expected " + expected);
        return lines.front();
    }

    // The parsed form of an untagged line (the session gives it without "*")
    std::optional<lexis::parsed> parsed(const std::shared_ptr<lexis::line_t>& line) {
        auto copy = std::make_shared<lexis::line_t>(*line);
        if (!copy->empty()) copy->erase(copy->begin());
        return lexis::parse(copy);
    }

    std::shared_ptr<lexis::msg_att> fetched(const std::string& name, const std::string& raw) {
        const auto lines = read(raw);
        if (lines.size() != 1) {
            check(false, name, std::to_string(lines.size()) + " lines");
            return nullptr;
        }
        const auto result = parsed(lines.front());
        if (!result || !result->valid()) {
            check(false, name, "not parsed: " + dump(*lines.front()));
            return nullptr;
        }
        for (const auto& arg : result->args)
            if (const auto att = std::get_if<std::shared_ptr<lexis::msg_att>>(&arg)) return *att;
        check(false, name, "no attributes");
        return nullptr;
    }

    void valid(const std::string& name, const std::string& raw) {
        const auto lines = read(raw + "\r\n");
        const auto result = lines.size() == 1 ? parsed(lines.front()) : std::nullopt;
        check(result && result->valid(), name, lines.empty() ? "no line" : dump(*lines.front()));
    }

    void tokens() {
        tree("status with a code", "* OK [UIDVALIDITY 3857529045] UIDs valid", "* OK [UIDVALIDITY #3857529045] UIDs valid");
        tree("tagged NO with a code", "A002 NO [TRYCREATE] Mailbox doesn't exist", "A002 NO [TRYCREATE] Mailbox doesn't exist");
        tree("a code with a list", "* OK [PERMANENTFLAGS (\\Deleted \\Seen \\*)] Limited", "* OK [PERMANENTFLAGS (\\Deleted \\Seen \\*)] Limited");
        tree("continuation", "+ Ready for literal data", "+ Ready for literal data");
        tree("empty continuation", "+ ", "+");
        tree("LIST with the empty name", "* LIST (\\Noselect) \"/\" \"\"", "* LIST (\\Noselect) \"/\" \"\"");
        tree("the escapes of a quoted string", R"(* LIST () "/" "a \"b\" \\ c")", R"(* LIST () "/" "a "b" \ c")");
        tree("UTF-8 in a quoted string", "* LIST () \"/\" \"Входящие/Важное\"", "* LIST () \"/\" \"Входящие/Важное\"");
        tree("empty lists", "* FLAGS ()", "* FLAGS ()");
        tree("empty SEARCH", "* SEARCH", "* SEARCH");
        tree("NIL and nil", "* NAMESPACE ((\"\" \"/\")) NIL nil", "* NAMESPACE ((\"\" \"/\")) NIL NIL");
        tree("a number too big for 64 bits is a word", "* SEARCH 18446744073709551615 18446744073709551616",
            "* SEARCH #18446744073709551615 18446744073709551616");
        tree("nested parentheses", "* THREAD (2)(3 6 (4 23)(44 7 96))", "* THREAD (#2) (#3 #6 (#4 #23) (#44 #7 #96))");
        tree("a section with an offset", "* 1 FETCH (BODY[HEADER.FIELDS (DATE FROM)]<0> \"x\")",
            "* #1 FETCH (BODY [HEADER.FIELDS (DATE FROM)] <#0> \"x\")");
        tree("an unclosed list is closed", "* LIST (\\Noselect \"/\" \"x\"", "* LIST (\\Noselect \"/\" \"x\")");
        tree("brackets in a string are text", "* OK \"[not a code]\" text", "* OK \"[not a code]\" text");

        const auto two = read("* 1 FETCH (BODY[TEXT] {5}\r\n(a)\r\n UID 7)\r\n* 2 EXISTS\r\n");
        check(two.size() == 2 && dump(*two[0]) == "* #1 FETCH (BODY [TEXT] \"(a)\r\n\" UID #7)" && dump(*two[1]) == "* #2 EXISTS",
            "a literal with parentheses and CRLF in it", two.empty() ? "" : dump(*two[0]));
        const auto empty_literal = read("* 1 FETCH (BODY[] {0}\r\n)\r\n");
        check(empty_literal.size() == 1 && dump(*empty_literal[0]) == "* #1 FETCH (BODY [] \"\")", "an empty literal");
        const auto two_literals = read("* LIST () {1}\r\n/ {3}\r\nabc\r\n");
        check(two_literals.size() == 1 && dump(*two_literals[0]) == "* LIST () \"/\" \"abc\"", "two literals in one line");

        check(lexis::literal_size("* 1 FETCH (BODY[] {123}") == 123u, "literal_size of {123}");
        check(!lexis::literal_size("* OK no literal"), "literal_size without a literal");
        check(!lexis::literal_size("* OK {abc}"), "literal_size of {abc}");
        check(!lexis::literal_size("* OK {99999999999999999999999}"), "literal_size too big");
    }

    void long_literal() {
        std::string data;
        for (int i = 0; data.size() < 1024 * 1024; ++i) data += "Line " + std::to_string(i) + " (with \"quotes\" and ) {5}\r\n";
        const auto att = fetched("a literal of 1 MB", "* 9 FETCH (UID 99 BODY[] {" + std::to_string(data.size()) + "}\r\n" + data + " FLAGS (\\Seen))\r\n");
        if (!att) return;
        check(att->uid == 99u, "the UID after a long literal");
        check(att->sections.size() == 1 && att->sections.front().data == data, "the data of a long literal");
        check(att->flags && att->flags->size() == 1, "the flags after a long literal");
    }

    void fetch() {
        // RFC 3501, 7.4.2
        const auto att = fetched("FETCH of RFC 3501",
            "* 12 FETCH (FLAGS (\\Seen) INTERNALDATE \"17-Jul-1996 02:44:25 -0700\" RFC822.SIZE 4286 ENVELOPE (\"Wed, 17 Jul 1996 "
            "02:23:25 -0700 (PDT)\" \"IMAP4rev1 WG mtg summary and minutes\" ((\"Terry Gray\" NIL \"gray\" \"cac.washington.edu\")) "
            "((\"Terry Gray\" NIL \"gray\" \"cac.washington.edu\")) ((\"Terry Gray\" NIL \"gray\" \"cac.washington.edu\")) "
            "((NIL NIL \"imap\" \"cac.washington.edu\")) ((NIL NIL \"minutes\" \"CNRI.Reston.VA.US\")(\"John Klensin\" NIL "
            "\"KLENSIN\" \"MIT.EDU\")) NIL NIL \"<B27397-0100000@cac.washington.edu>\") BODY (\"TEXT\" \"PLAIN\" (\"CHARSET\" "
            "\"US-ASCII\") NIL NIL \"7BIT\" 3028 92))\r\n");
        if (att) {
            check(att->size == 4286u, "RFC822.SIZE");
            check(att->flags && att->flags->size() == 1 && att->flags->front() == "\\Seen", "FLAGS");
            check(att->internal_date == "17-Jul-1996 02:44:25 -0700", "INTERNALDATE");
            check(att->env && att->env->subject == "IMAP4rev1 WG mtg summary and minutes", "the subject of ENVELOPE");
            check(att->env && att->env->cc.size() == 2 && att->env->cc[1].name == "John Klensin", "the second address of CC");
            check(att->env && att->env->bcc.empty() && !att->env->in_reply_to, "NIL in ENVELOPE");
            check(att->body_structure && att->body_structure->type == "TEXT" && att->body_structure->size == 3028u, "BODY");
        }

        // A subject as a literal, as Gmail sends a subject with a line break or 8-bit text
        const auto literal_subject = fetched("a literal in ENVELOPE",
            "* 1 FETCH (UID 5 ENVELOPE (NIL {12}\r\nПривет NIL NIL NIL NIL NIL NIL NIL NIL))\r\n");
        check(literal_subject && literal_subject->env && literal_subject->env->subject == "Привет", "the subject from a literal");

        // RFC 9051, 7.5.2: a multipart in a multipart
        const auto nested = fetched("a nested BODYSTRUCTURE",
            "* 3 FETCH (BODYSTRUCTURE ((\"TEXT\" \"PLAIN\" (\"CHARSET\" \"UTF-8\") NIL NIL \"7BIT\" 10 1 NIL NIL NIL NIL)"
            "((\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 5 1 NIL NIL NIL NIL)(\"TEXT\" \"HTML\" NIL NIL NIL \"QUOTED-PRINTABLE\" 50 2 NIL NIL NIL NIL)"
            " \"ALTERNATIVE\" (\"BOUNDARY\" \"b2\") NIL NIL NIL)"
            "(\"APPLICATION\" \"PDF\" (\"NAME\" \"a.pdf\") NIL NIL \"BASE64\" 4000 NIL (\"ATTACHMENT\" (\"FILENAME\" \"a.pdf\")) NIL NIL)"
            " \"MIXED\" (\"BOUNDARY\" \"b1\") NIL NIL NIL))\r\n");
        if (nested && nested->body_structure) {
            const auto& top = *nested->body_structure;
            check(top.subtype == "MIXED" && top.parts.size() == 3, "the parts of MIXED");
            check(top.parts.size() == 3 && top.parts[1].subtype == "ALTERNATIVE" && top.parts[1].parts.size() == 2, "the parts of ALTERNATIVE");
            check(top.parts.size() == 3 && top.parts[2].encoding == "BASE64" && top.parts[2].size == 4000u, "the attachment");
            check(top.parts.size() == 3 && top.parts[2].disposition == "ATTACHMENT" && top.parts[2].disposition_parameters.size() == 1
                && top.parts[2].disposition_parameters[0].value == "a.pdf", "the disposition of the attachment");
            check(top.parts.size() == 3 && !top.parts[0].disposition && !top.parts[1].disposition && !top.disposition, "NIL dispositions");
        } else
            check(false, "a nested BODYSTRUCTURE", "no structure");

        const auto partial = fetched("a partial body", "* 2 FETCH (UID 8 BODY[1.2]<100> \"abc\")\r\n");
        check(partial && partial->sections.size() == 1 && partial->sections[0].section == "1.2" && partial->sections[0].origin == 100u
            && partial->sections[0].data == "abc", "the section and the origin");
        const auto nil_body = fetched("NIL as a body", "* 2 FETCH (BODY[HEADER] NIL)\r\n");
        check(nil_body && nil_body->sections.size() == 1 && !nil_body->sections[0].data, "NIL data");

        const auto sections = fetched("sections, partial and BINARY",
            "* 1 FETCH (UID 7 BODY.PEEK[1.2]<5> \"abc\" BINARY.PEEK[1] \"xy\" BINARY.SIZE[1] 2"
            " BODY[HEADER.FIELDS (FROM SUBJECT)] \"From: a\\r\\n\")\r\n");
        if (sections) {
            check(sections->sections.size() == 4, "four sections");
            if (sections->sections.size() == 4) {
                check(sections->sections[0].section == "1.2" && sections->sections[0].origin == 5u
                    && sections->sections[0].data == "abc" && !sections->sections[0].binary, "partial section");
                check(sections->sections[1].section == "1" && sections->sections[1].binary && sections->sections[1].data == "xy",
                    "BINARY section");
                check(sections->sections[2].section == "1" && !sections->sections[2].binary && sections->sections[2].size_only
                    && sections->sections[2].size == 2u, "BINARY.SIZE section");
                check(sections->sections[3].section == "HEADER.FIELDS (FROM SUBJECT)", "HEADER.FIELDS section");
            }
        }
    }

    void message_body() {
        namespace imap = ashprenger::mail::imap;
        const auto message_of = [](const std::string& name, const std::string& raw) -> std::shared_ptr<imap::message> {
            const auto lines = read(raw);
            const auto result = lines.size() == 1 ? parsed(lines.front()) : std::nullopt;
            if (!result) return check(false, name, "not parsed"), nullptr;
            const auto obj = imap::detail::access::create_object(*result);
            if (!obj || obj->type() != imap::object::t_message) return check(false, name, "not a message"), nullptr;
            return std::static_pointer_cast<imap::message>(obj);
        };

        const std::string whole = "From: a@example.com\r\nSubject: hi\r\n\r\nHello\r\n";
        const auto full = message_of("BODY[]", "* 1 FETCH (UID 7 BODY[] {" + std::to_string(whole.size()) + "}\r\n" + whole + ")\r\n");
        check(full && full->body() && *full->body() == whole, "the whole message from BODY[]");
        check(full && full->uid() == 7u, "the UID next to BODY[]");

        const auto peek = message_of("BODY.PEEK[]", "* 1 FETCH (BODY.PEEK[] {3}\r\nabc)\r\n");
        check(peek && peek->body() && *peek->body() == "abc", "the whole message from BODY.PEEK[]");

        const auto rfc822 = message_of("RFC822", "* 1 FETCH (RFC822 {3}\r\nabc)\r\n");
        check(rfc822 && rfc822->body() && *rfc822->body() == "abc", "the whole message from RFC822");

        // The name of the item may be split: an atom and a code
        const auto spaced = message_of("BODY []", "* 1 FETCH (BODY [] {3}\r\nabc)\r\n");
        check(spaced && spaced->body() && *spaced->body() == "abc", "the whole message from BODY []");
        const auto spaced_peek = message_of("BODY.PEEK []", "* 1 FETCH (BODY.PEEK [] {3}\r\nabc)\r\n");
        check(spaced_peek && spaced_peek->body() && *spaced_peek->body() == "abc", "the whole message from BODY.PEEK []");
        const auto spaced_header = message_of("BODY [HEADER]", "* 1 FETCH (BODY [HEADER] {3}\r\nabc)\r\n");
        check(spaced_header && !spaced_header->body(), "a header in BODY [HEADER] is not the whole message");
        const auto text = message_of("RFC822.TEXT", "* 1 FETCH (RFC822.TEXT {3}\r\nabc)\r\n");
        check(text && text->body() && *text->body() == "abc", "the whole message from RFC822.TEXT");
        const auto text_header = message_of("RFC822.HEADER", "* 1 FETCH (RFC822.HEADER {3}\r\nabc)\r\n");
        check(text_header && !text_header->body(), "a header in RFC822.HEADER is not the whole message");
        const auto text_nil = message_of("NIL RFC822.TEXT", "* 1 FETCH (RFC822.TEXT NIL)\r\n");
        check(text_nil && !text_nil->body(), "NIL RFC822.TEXT");

        const auto header = message_of("BODY[HEADER]", "* 1 FETCH (BODY[HEADER] {3}\r\nabc)\r\n");
        check(header && !header->body(), "a header is not the whole message");
        const auto partial = message_of("a partial BODY[]", "* 1 FETCH (BODY[]<0> {3}\r\nabc)\r\n");
        check(partial && !partial->body(), "a partial BODY[] is not the whole message");
        const auto nil = message_of("NIL BODY[]", "* 1 FETCH (BODY[] NIL)\r\n");
        check(nil && !nil->body(), "NIL BODY[]");

        if (full) {
            const auto json = full->as_json();
            check(json.contains("MESSAGE") && json.at("MESSAGE").contains("body") && json.at("MESSAGE").at("body") == whole,
                "the body in JSON");
        }
        if (header) check(!header->as_json().at("MESSAGE").contains("body"), "no body in JSON when it is not asked");
    }

    void responses() {
        valid("CAPABILITY", "* CAPABILITY IMAP4rev2 IMAP4rev1 AUTH=PLAIN LITERAL+ THREAD=REFERENCES");
        valid("EXISTS", "* 23 EXISTS");
        valid("EXPUNGE", "* 44 EXPUNGE");
        valid("STATUS of RFC 9051", "* STATUS blurdybloop (MESSAGES 231 UIDNEXT 44292)");
        valid("STATUS with a quoted name", "* STATUS \"Входящие\" (MESSAGES 0)");
        valid("LIST of RFC 9051", "* LIST (\\Noselect) \"/\" ~/Mail/foo");
        valid("LIST with an extension", "* LIST (\\Subscribed) \"/\" \"Fruit/Banana\" (\"CHILDINFO\" (\"SUBSCRIBED\"))");
        valid("NAMESPACE", "* NAMESPACE ((\"\" \"/\")) ((\"~\" \"/\")) ((\"#shared/\" \"/\")(\"#public/\" \"/\"))");
        valid("SEARCH", "* SEARCH 2 84 882");
        valid("ESEARCH", "* ESEARCH (TAG \"A282\") UID MIN 2 COUNT 3 ALL 2,10:11");
        valid("SORT", "* SORT 2 3 6");
        valid("THREAD", "* THREAD (166)(167)(168)(169)(172)(170)(171)(173)(174 (175)(176)(178)(181)(180))(179)");
        valid("QUOTA", "* QUOTA \"\" (STORAGE 10 512)");
        valid("QUOTAROOT", "* QUOTAROOT INBOX \"\"");
        valid("QUOTAROOT with two roots", "* QUOTAROOT comp.mail.mime \"\" user.alice");
        valid("ACL", "* ACL INBOX Fred rwipslxetad anyone l");
        valid("MYRIGHTS", "* MYRIGHTS INBOX rwiptsldaex");
        valid("METADATA", "* METADATA \"INBOX\" (/private/comment \"My own comment\")");
        valid("METADATA with a literal", "* METADATA \"INBOX\" (/private/comment {4}\r\nab\r\n)");
        valid("ENABLED", "* ENABLED UTF8=ACCEPT");
        valid("ID", "* ID (\"name\" \"Cyrus\" \"version\" \"1.5\")");
        valid("ID NIL", "* ID NIL");
        valid("FLAGS", "* FLAGS (\\Answered \\Flagged \\Deleted \\Seen \\Draft $Forwarded)");
        valid("BYE", "* BYE Autologout; idle for too long");
        valid("an unknown code", "* OK [X-SOMETHING 1 2 (3)] text");
    }

    void mailbox_names() {
        // RFC 3501, 5.1.3
        check(lexis::decode_mailbox("~peter/mail/&U,BTFw-/&ZeVnLIqe-") == "~peter/mail/台北/日本語", "decode of RFC 3501");
        check(lexis::encode_mailbox("~peter/mail/台北/日本語") == "~peter/mail/&U,BTFw-/&ZeVnLIqe-", "encode of RFC 3501");
        check(lexis::decode_mailbox("[Gmail]/&BB4EQgQ,BEAEMAQyBDsENQQ9BD0ESwQ1-") == "[Gmail]/Отправленные", "decode of Gmail");
        check(lexis::encode_mailbox("A & B") == "A &- B" && lexis::decode_mailbox("A &- B") == "A & B", "the ampersand");
        for (const std::string name : {"Входящие", "😀 smile", "a&b&c", "Тест & ✓ 😀", "plain"})
            check(lexis::decode_mailbox(lexis::encode_mailbox(name)) == name, "the round trip of " + name);
        check(lexis::decode_mailbox("broken &abc") == "broken &abc", "an unclosed shift is kept");
        check(lexis::encode_mailbox("\xFF\xFE") == "\xFF\xFE", "invalid UTF-8 is kept");
    }

    void found_ranges() {
        namespace imap = ashprenger::mail::imap;
        const auto lines = read("* ESEARCH (TAG \"A1\") UID ALL 1:1000000,1000005,1000007:1000008\r\n");
        const auto result = lines.size() == 1 ? parsed(lines.front()) : std::nullopt;
        if (!result) return check(false, "ESEARCH is parsed");
        const auto found = std::dynamic_pointer_cast<imap::found>(imap::detail::access::create_object(*result));
        if (!found) return check(false, "ESEARCH gives found");
        check(found->size() == 1000003 && found->ranges().size() == 3, "ALL 1:1000000 is one range", std::to_string(found->size()));
        check((*found)[0] == 1 && (*found)[999999] == 1000000 && (*found)[1000000] == 1000005 && (*found)[1000002] == 1000008, "operator[]");
        check(found->contains(500000) && !found->contains(1000006) && found->back() == 1000008, "contains and back");
        std::vector<uint64_t> walked;
        for (auto it = found->begin(); it != found->end() && walked.size() < 3; ++it) walked.push_back(*it);
        check(walked == std::vector<uint64_t>{1, 2, 3}, "the walk");
        std::size_t count = 0;
        for ([[maybe_unused]] const auto n : *found) ++count;
        check(count == found->size(), "the walk to the end");
        check(imap::detail::access::str(imap::message_set::uids(*found)) == "1:1000000,1000005,1000007:1000008", "message_set from the ranges");
        check(imap::detail::access::str(imap::message_set::uids(std::vector<int>{9, 3, 4, 5, 9, 1})) == "1,3:5,9", "message_set joins and sorts");
        check(imap::message_set::uid(4294967295ULL).valid(), "the largest 32-bit UID is valid");
        check(!imap::message_set::uid(0).valid(), "UID 0 is invalid");
        check(!imap::message_set::uid(4294967296ULL).valid(), "UID above 32 bits is invalid");
        check(!imap::message_set::uid_range(10, 5).valid(), "a reversed range is invalid");
        check(imap::message_set::all_uids().valid() && imap::detail::access::str(imap::message_set::all_uids()) == "1:*", "all UIDs is a wildcard");
        check(!imap::message_set::sequence(4294967296ULL).valid(), "a sequence number above 32 bits is invalid");
        check(!imap::message_set::uids(std::vector<uint64_t>{1, 4294967296ULL}).valid(), "uids() rejects a value above 32 bits");
        check(!imap::message_set::from_uids({{1, 4294967296ULL}}).valid(), "from_uids() rejects a value above 32 bits");
        check(found->tag() == "A1" && found->is_uid(), "the tag and UID of ESEARCH");

        const auto meta = read("* ESEARCH (TAG \"A7\") UID MIN 2 MAX 99 COUNT 3 ALL 2,10:11\r\n");
        const auto meta_parsed = meta.size() == 1 ? parsed(meta.front()) : std::nullopt;
        const auto meta_found = meta_parsed
            ? std::dynamic_pointer_cast<imap::found>(imap::detail::access::create_object(*meta_parsed)) : nullptr;
        if (!meta_found) return check(false, "ESEARCH with MIN/MAX/COUNT is built");
        check(meta_found->tag() == "A7" && meta_found->is_uid(), "ESEARCH correlator");
        check(meta_found->min() == 2u && meta_found->max() == 99u && meta_found->count() == 3u, "MIN, MAX and COUNT");
        check(meta_found->size() == 3 && meta_found->front() == 2 && meta_found->back() == 11, "ALL next to MIN/MAX/COUNT");

        const auto partial = read("* ESEARCH (TAG \"A8\") UID PARTIAL (1:2 5,8:9) COUNT 4\r\n");
        const auto partial_parsed = partial.size() == 1 ? parsed(partial.front()) : std::nullopt;
        const auto partial_found = partial_parsed
            ? std::dynamic_pointer_cast<imap::found>(imap::detail::access::create_object(*partial_parsed)) : nullptr;
        if (!partial_found) return check(false, "PARTIAL ESEARCH is built");
        check(partial_found->partials().size() == 1 && partial_found->partials()[0].first == 1 && partial_found->partials()[0].last == 2,
            "the range of PARTIAL");
        check(partial_found->partials()[0].ranges.size() == 2 && partial_found->partials()[0].ranges[0] == std::pair<uint64_t, uint64_t>{5, 5}
            && partial_found->partials()[0].ranges[1] == std::pair<uint64_t, uint64_t>{8, 9}, "the numbers of PARTIAL");
        check(partial_found->size() == 3 && partial_found->count() == 4u, "PARTIAL numbers are in found, COUNT is kept");
    }

    void nesting_limit() {
        lexis::line_builder shallow;
        shallow.feed(std::string(32, '(') + std::string(32, ')'));
        check(!shallow.overflow(), "32 nested groups are allowed");
        lexis::line_builder deep;
        deep.feed(std::string(40, '('));
        check(deep.overflow(), "more than 32 nested groups set the overflow flag");
    }

    void outgoing() {
        check(lexis::quote("simple") == "\"simple\"", "quote of a word");
        check(lexis::quote("a\"b\\c") == "\"a\\\"b\\\\c\"", "quote with the escapes");
        check(lexis::quote("a\r\nb") == lexis::make_literal("a\r\nb"), "a line break makes a literal");
        check(lexis::quote("Привет") == lexis::make_literal("Привет"), "8-bit text makes a literal");
        check(!lexis::quote(std::string_view("a\0b", 3)), "NUL cannot be sent");
        check(lexis::is_atom("$Label") && !lexis::is_atom("a b") && !lexis::is_atom("(x"), "is_atom");
        const auto command = "A1 LOGIN " + lexis::make_literal("user") + " " + lexis::make_literal("secret");
        const auto chunks = lexis::split_literals(command, lexis::literal_mode::sync);
        check(chunks.size() == 3 && chunks[0].wait && chunks[0].text == "A1 LOGIN {4}" && chunks[1].wait && chunks[1].text == "user {6}"
            && !chunks[2].wait && chunks[2].text == "secret", "synchronizing literals wait for \"+\"");
        const auto plus = lexis::split_literals(command, lexis::literal_mode::plus);
        check(std::ranges::none_of(plus, [](const auto& c) { return c.wait; }) && !plus.empty() && plus[0].text.find("{4+}") != std::string::npos,
            "LITERAL+ waits for nothing");
    }
}

int main() {
    tokens();
    long_literal();
    fetch();
    message_body();
    responses();
    mailbox_names();
    found_ranges();
    outgoing();
    nesting_limit();
    std::cout << checks - failures << " passed, " << failures << " failed" << std::endl;
    return failures == 0 ? 0 : 1;
}
