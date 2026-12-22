// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Tests of the shared message module without a server: parsing of raw MIME into mail::message.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <ashprenger/mail/message/message.h>
#include <ashprenger/mail/message/raw.h>

using namespace ashprenger::mail;

int main() {
    int failures = 0;
    const auto check = [&](const bool ok, const char* name) {
        if (!ok) { ++failures; std::cout << "FAIL  " << name << "\n"; }
    };

    const std::string raw =
        "From: =?UTF-8?B?0JDQvdC90LA=?= <anna@example.com>\r\n"
        "To: bob@example.com\r\n"
        "Subject: =?UTF-8?B?0J/RgNC40LLQtdGC?=\r\n"
        "Date: Tue, 22 Dec 2026 10:00:00 +0000\r\n"
        "Message-ID: <1@example.com>\r\n"
        "X-Test: yes\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"b1\"\r\n"
        "\r\n"
        "--b1\r\n"
        "Content-Type: text/plain; charset=UTF-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "0J/RgNC40LLQtdGC\r\n"
        "--b1\r\n"
        "Content-Type: text/html; charset=UTF-8\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n"
        "\r\n"
        "<p>=D0=9F=D1=80=D0=B8=D0=B2=D0=B5=D1=82</p>\r\n"
        "--b1\r\n"
        "Content-Type: application/pdf; name=\"a.pdf\"\r\n"
        "Content-Disposition: attachment; filename=\"a.pdf\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "JVBERi0xLjQK\r\n"
        "--b1--\r\n";

    const auto parsed = message::parse(raw);
    check(parsed.has_value(), "parsed");
    if (!parsed) return 1;
    check(parsed->from() && parsed->from()->name == "Анна" && parsed->from()->email == "anna@example.com", "from");
    check(parsed->to().size() == 1 && parsed->to()[0].email == "bob@example.com", "to");
    check(parsed->subject() == "Привет", "subject");
    check(parsed->date() == "Tue, 22 Dec 2026 10:00:00 +0000", "date");
    check(parsed->message_id() == "<1@example.com>", "message-id");
    check(parsed->text() == "Привет", "base64 text and charset");
    check(parsed->html() == "<p>Привет</p>", "quoted-printable html");
    check(parsed->attachments().size() == 1, "one attachment");
    if (!parsed->attachments().empty()) {
        const auto& file = parsed->attachments()[0];
        check(file.filename == "a.pdf" && file.content_type == "application/pdf", "attachment name and type");
        check(file.disposition == "attachment" && file.data == "%PDF-1.4\n" && file.size == 9, "attachment bytes");
    }
    check(!parsed->headers().empty() && parsed->headers().front().first == "X-Test"
        && parsed->headers().front().second == "yes", "custom header");
    check(!message::parse(""), "empty is not a message");

    const address me {"Я", "me@example.com"};
    message via_address;
    via_address.from(me).to(address {"Анна", "anna@example.com"}).cc(address {"Борис", "bob@example.com"})
        .bcc(address {"Секрет", "secret@example.com"}).reply_to(me);
    check(via_address.from() && via_address.from()->name == "Я" && via_address.from()->email == "me@example.com"
        && via_address.to().size() == 1 && via_address.to()[0].email == "anna@example.com"
        && via_address.cc().size() == 1 && via_address.cc()[0].name == "Борис"
        && via_address.bcc().size() == 1 && via_address.bcc()[0].email == "secret@example.com"
        && via_address.reply_to().size() == 1 && via_address.reply_to()[0].email == "me@example.com",
        "address overloads");
    check(via_address.valid(), "a message built with address overloads is valid");
    const auto reply = parsed->reply(me, false, "Ответ");
    check(reply.from() && reply.from()->email == "me@example.com", "reply from me");
    check(reply.to().size() == 1 && reply.to()[0].email == "anna@example.com", "reply to the sender");
    check(reply.subject() == "Re: Привет", "reply subject");
    check(reply.text().starts_with("Ответ\n\nOn Tue, 22 Dec 2026 10:00:00 +0000, Анна <anna@example.com> wrote:\n> Привет\n"),
        "reply quotes the text");
    check(reply.html() == "<blockquote><p>Привет</p></blockquote>", "reply quotes the html");
    bool has_in_reply = false, has_references = false;
    for (const auto& [name, value] : reply.headers()) {
        if (name == "In-Reply-To" && value == "<1@example.com>") has_in_reply = true;
        if (name == "References" && value == "<1@example.com>") has_references = true;
    }
    check(has_in_reply && has_references, "reply thread headers");
    check(reply.valid(), "reply is valid");

    const auto reply_all = parsed->reply(me, true);
    check(reply_all.to().size() == 1 && reply_all.to()[0].email == "anna@example.com"
        && reply_all.cc().size() == 1 && reply_all.cc()[0].email == "bob@example.com", "reply all");
    const auto expected_self_cc = parsed->reply(me, true);
    check(expected_self_cc.cc().size() == 1, "reply all does not copy to me");

    const auto forward = parsed->forward(me, {"Босс", "boss@example.com"}, "Пересылаю");
    check(forward.from() && forward.from()->email == "me@example.com", "forward from me");
    check(forward.to().size() == 1 && forward.to()[0].email == "boss@example.com", "forward to");
    check(forward.subject() == "Fwd: Привет", "forward subject");
    check(forward.text().starts_with("Пересылаю\n\n---------- Forwarded message ----------\nFrom: Анна <anna@example.com>"),
        "forward header block");
    check(forward.text().find("> ") == std::string::npos && forward.text().find("Привет") != std::string::npos, "forward keeps the text");
    check(forward.html().find("<blockquote><p>Привет</p></blockquote>") != std::string::npos, "forward keeps the html");
    check(forward.attachments().size() == 1 && forward.attachments()[0].data == "%PDF-1.4\n", "forward copies attachments");
    check(forward.valid(), "forward is valid");

    const auto reply_to_all = parsed->reply_all(me, "Всем");
    check(reply_to_all.to().size() == 1 && reply_to_all.cc().size() == 1, "reply_all");
    const auto auto_reply = parsed->auto_reply(me, "Я в отпуске");
    check(auto_reply.subject() == "Auto: Re: Привет", "auto_reply subject");
    check(auto_reply.header("Auto-Submitted") == "auto-replied", "auto_reply header");

    const auto redirected = parsed->resend({"Новый", "new@example.com"});
    check(redirected.to().empty() && redirected.cc().empty() && redirected.bcc().size() == 1
        && redirected.bcc()[0].email == "new@example.com", "resend recipients");
    check(redirected.header("To") == "bob@example.com", "resend keeps To in the header");
    const auto redirected_raw = redirected.to_raw();
    check(redirected_raw && redirected_raw->find("To: bob@example.com") != std::string::npos
        && redirected_raw->find("To: new@example.com") == std::string::npos, "resend raw headers");
    check(parsed->draft_copy().subject() == "Привет", "draft_copy");

    const auto raw_text = parsed->to_raw();
    check(raw_text && raw_text->find("Subject:") != std::string::npos && raw_text->find("MIME-Version:") != std::string::npos, "to_raw");
    check(!parsed->serialize().empty() && parsed->serialize().find("MIME-Version:") != std::string::npos, "serialize");
    const auto digest = parsed->compute_digest();
    check(digest.size() == 64 && digest.find_first_not_of("0123456789abcdef") == std::string::npos, "compute_digest");

    message html_only;
    html_only.from("a@example.com").to("b@example.com").html("<p>Hi &amp; bye</p><p>second</p>");
    check(html_only.plain_text().find("Hi & bye") != std::string::npos, "plain_text from html");
    check(html_only.text_or_html() == html_only.html(), "text_or_html chooses html");
    check(parsed->text_or_html() == parsed->text(), "text_or_html chooses text");
    check(html_only.preview(8).size() <= 8 && html_only.preview(8).ends_with("..."), "preview");

    const auto no_files = parsed->without_attachments();
    check(no_files.attachments().empty() && !no_files.text().empty(), "without_attachments");
    const auto plain = parsed->text_only();
    check(plain.attachments().empty() && plain.html().empty() && !plain.text().empty(), "text_only");
    const auto meta = parsed->metadata_only();
    check(meta.attachments().empty() && meta.html().empty() && meta.text().empty() && meta.subject() == "Привет", "metadata_only");

    check(parsed->as_attachment().content_type == "message/rfc822" && !parsed->as_attachment().data.empty(), "as_attachment");
    message outer;
    outer.from("a@example.com").to("b@example.com").subject("Outer").text("See attached").attach_message(*parsed);
    const auto outer_raw = outer.to_raw();
    check(outer.attachments().size() == 1 && outer.attachments()[0].content_type == "message/rfc822"
        && outer_raw && outer_raw->find("message/rfc822") != std::string::npos, "attach_message");

    check(parsed->parts_of_type("application/pdf").size() == 1 && parsed->parts_of_type("APPLICATION/PDF")[0] == "%PDF-1.4\n",
        "parts_of_type");

    const auto dir = std::filesystem::temp_directory_path() / "ashprenger_message_test";
    std::filesystem::remove_all(dir);
    const auto saved = parsed->save_attachments(dir.string());
    check(saved.size() == 1 && std::filesystem::exists(saved.front()), "save_attachments returned a path");
    if (!saved.empty()) {
        std::ifstream input(saved.front(), std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        check(bytes == "%PDF-1.4\n", "save_attachments bytes");
    }
    std::filesystem::remove_all(dir);

    message inline_message;
    inline_message.from("a@example.com").to("b@example.com").html("<img src=\"cid:logo\">")
        .attach_inline("logo", "logo.png", "image/png", "PNG").attach("a.txt", "text/plain", "text");
    inline_message.strip_inline();
    check(inline_message.attachments().size() == 1 && inline_message.attachments()[0].filename == "a.txt", "strip_inline");

    const auto target = parsed->reply_target();
    check(target && target->email == "anna@example.com", "reply_target");
    const auto thread = parsed->thread_headers();
    check(thread.size() == 2 && thread[0].first == "In-Reply-To" && thread[0].second == "<1@example.com>"
        && thread[1].first == "References", "thread_headers");
    message quoted;
    quoted.text("first\n> old\n>> older\nsecond");
    check(quoted.trim_quoted().text() == "first\nsecond", "trim_quoted");

    message duplicates;
    duplicates.from("a@example.com").to("b@example.com").to("B@example.com").cc("b@example.com").cc("c@example.com");
    duplicates.deduplicate_recipients();
    check(duplicates.to().size() == 1 && duplicates.cc().size() == 1 && duplicates.cc()[0].email == "c@example.com",
        "deduplicate_recipients");
    duplicates.header("X-A", "1").header("X-B", "2");
    message other_headers;
    other_headers.header("X-A", "other").header("X-C", "3");
    duplicates.merge_headers(other_headers);
    check(duplicates.header("X-A") == "1" && duplicates.header("X-C") == "3", "merge_headers");
    duplicates.remove_header("x-a");
    check(!duplicates.header("X-A"), "remove_header");

    // Domain helpers and the raw MIME/header layer
    {
        message m;
        m.from("a@example.com").to("b@example.com").subject("Domain").text("Text");
        m.attach("report.pdf", "%PDF-1.4\n");
        check(!m.attachments().empty() && m.attachments()[0].content_type == "application/pdf", "attach guesses the MIME type");
        m.attach_inline("logo", "logo.png", "PNG");
        check(m.attachments().back().content_type == "image/png" && m.attachments().back().content_id == "logo", "attach_inline guesses the MIME type");
        m.request_delivery_report(true);
        check(m.delivery_status() && m.delivery_status()->notify == dsn::failure && m.delivery_status()->full_message, "request_delivery_report");

        message calendar;
        calendar.attach("invite.ics", "text/calendar", "BEGIN:VCALENDAR");
        calendar.attach("card.vcf", "text/vcard", "BEGIN:VCARD");
        check(calendar.calendar_invites().size() == 1 && calendar.vcard_contacts().size() == 1, "calendar/vcard helpers");

        const auto raw_mime = raw::render(m);
        check(raw_mime.has_value(), "raw::render");
        auto parsed_raw = raw_mime ? raw::parse(*raw_mime) : std::nullopt;
        check(parsed_raw && parsed_raw->subject() == "Domain" && !parsed_raw->attachments().empty(), "raw::parse");
        raw::header(*parsed_raw, "X-Raw", "yes");
        check(raw::header(*parsed_raw, "X-Raw") == "yes", "raw::header");
        raw::remove_header(*parsed_raw, "X-Raw");
        check(!raw::header(*parsed_raw, "X-Raw"), "raw::remove_header");
        raw::attach(*parsed_raw, "x.bin", "application/octet-stream", "bytes");
        check(raw::parts_of_type(*parsed_raw, "application/octet-stream").size() == 1, "raw::attach and parts_of_type");
        check(!raw::digest(*parsed_raw).empty(), "raw::digest");
    }

    std::cout << (failures ? "message test failed\n" : "message test passed\n");
    return failures ? 1 : 0;
}
