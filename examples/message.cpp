// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Builds a mail::message and shows the helper operations that do not need any protocol.

#include <iostream>

#include <ashprenger/mail/message/message.h>

int main() {
    using namespace ashprenger::mail;

    message original;
    original.from("anna@example.com", "Anna")
        .to("me@example.com", "Me")
        .subject("Report")
        .text("Hello!\nAttached is the report.")
        .attach("report.txt", "text/plain", "quarterly report");

    // A reply keeps the conversation headers and quotes the original text.
    message reply = original.reply({"Me", "me@example.com"}, false, "Thanks, I will check it.");
    std::cout << "Reply subject: " << reply.subject() << "\n";

    // A forward copies the attachments and keeps the original text below the note.
    message forward = original.forward({"Me", "me@example.com"}, {"bob@example.com", "Bob"}, "FYI");
    std::cout << "Forward subject: " << forward.subject() << "\n";

    // A message can be rendered to raw MIME and parsed back.
    if (const auto raw = original.to_raw())
        if (const auto parsed = message::parse(*raw))
            std::cout << "Parsed " << parsed->attachments().size() << " attachment(s)\n";
    return 0;
}
